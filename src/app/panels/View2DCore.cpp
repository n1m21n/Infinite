// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
// The top and bottom bars use the side panel's compact row, so a bar slider and a panel slider are the same size.

float CompactRowH() { return PanelKit::Chip(); }

bool RetouchTool(int t)
{
   return (t >= kClone && t <= kBurn) || t == kSponge || t == kMedian || t == kUndoBrush || t == kColourReplace || t == kBgErase ||
          t == kRedEye || t == kInpaint || t == kPatternStamp;
}

bool BrushTool(int t) { return t == kBrush || t == kEraser || t == kMixer || t == kSelBrush || RetouchTool(t); }

[[maybe_unused]] bool PaintTool(int t) { return BrushTool(t) || t == kFill || t == kGradient; }

bool PixelTool(int t) { return (t >= kBrush && t <= kWand) || (t >= kGradient && t != kPerspective && t != kStylePick); }

// Whole steps for counts and degrees, two decimals for the rest.

const char* AdjFmt(int t)
{
   using S = Scene2DNode;
   if (t == S::kAdjShadowsHighlights)
      return "%.0f px";
   if (t == S::kAdjPixelate || t == S::kAdjHalftone)
      return "%.0f px";
   if (t == S::kAdjHue)
      return "%.0f\xC2\xB0";
   return t == S::kAdjDither || t == S::kAdjPosterize ? "%.0f" : "%.2f";
}

// Turns an RGB colour round the hue circle, keeping its value and saturation.

void HueTurn(float c[3], float degrees)
{
   float h = 0, sat = 0, v = 0;
   ImGui::ColorConvertRGBtoHSV(c[0], c[1], c[2], h, sat, v);
   h = std::fmod(h + degrees / tok::view2d_hue_turn_ratio + 1.0f, 1.0f);
   ImGui::ColorConvertHSVtoRGB(h, sat, v, c[0], c[1], c[2]);
}

double AnimNow() { return sAuditFrozen ? 0.0 : ImGui::GetTime(); }

const float* CropQuadF() { return &sCropQuad[0].x; }

// Self-tests never read the person's own clipboard: what is on it would change what Paste does.

bool OsClipboardOff()
{
   return std::getenv("INFINITE_VIEW2DTEST") != nullptr || std::getenv("INFINITE_SELFTEST") != nullptr ||
          std::getenv("INFINITE_MENUALIVETEST") != nullptr;
}

// Paste has work when the layer clipboard holds layers or the system clipboard holds a picture (PasteFromOs).

// The system clipboard is read once per menu opening, not every frame the menu shows.

bool CanPaste()
{
   static int sAsked = -10;
   static bool sOsPicture = false;
   if (ImGui::GetFrameCount() - sAsked > 1)
   {
      std::vector<unsigned char> png, rgba;
      int w = 0, h = 0;
      sOsPicture = !OsClipboardOff() && Platform::ClipboardImage(png, rgba, w, h);
   }
   sAsked = ImGui::GetFrameCount();
   return !sClip.empty() || sOsPicture;
}

// A dimmed menu row's hover says why it cannot act (the reason stays out of the row so the menu stays narrow);

// `why` comes translated.

void WhyOff(bool can, const char* why)
{
   if (!can && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      HelpTip("%s", why);
}

bool ItemIf(const char* label, bool can, const char* why, const char* shortcut)
{
   const bool hit = MenuParts::Item(label, shortcut, false, can);
   WhyOff(can, why);
   return hit && can;
}

// A paint layer with no pixel on it (a new one): nothing to select, match, mask or read.

bool LayerBlank(Scene2DNode* doc, int id)
{
   const Layer* l = doc->FindLayer(id);
   float r[4];
   return l != nullptr && l->kind == Kind::Paint && !ContentRect(doc, *l, r);
}

// The texture the canvas shows: the document's own, or (Proof Colours / Gamut Warning on) a display-only copy run

// through GetProofDef. Saved and exported pixels never pass through here.

unsigned ProofTexture(INode* doc, bool proof, bool warn, int target)
{
   const unsigned tex = doc ? doc->GetOutputTexture() : 0;
   if (tex == 0 || (!proof && !warn))
      return tex;
   static ProofInput* in = new ProofInput();
   static FilterNode* node = [] { FilterNode* n = new FilterNode(GetProofDef()); n->Input().Connect(in); return n; }();
   static int frame = 0;
   in->doc = doc;
   node->SetParamValue(0, 0, (float)std::clamp(target, 0, 2));
   node->SetParamValue(1, 0, proof ? 1.0f : 0.0f);
   node->SetParamValue(2, 0, warn ? 1.0f : 0.0f);
   node->CookIfNeeded(++frame);
   const unsigned out = node->GetOutputTexture();
   return out != 0 ? out : tex;
}

// Click-a-node-on-the-canvas mode, as the 3D View has: 0 off, 1 add the picked node as a layer, 2 replace the active layer's source.

// Canvas Link picks: add a node as a layer, or replace the selected layer's source (CanvasLink.h).

CanvasLink::Spec PickSpec(bool replace)
{
   CanvasLink::Spec spec;
   spec.owner = replace ? "v2d.replace" : "v2d.addnode";
   spec.kind = T("picture node");
   spec.accepts = [](const GraphNode& gn) { return dynamic_cast<const Scene2DNode*>(gn.node.get()) == nullptr && View2DCanAdd(gn); };
   spec.onPicked = [replace](uint64_t uid)
   {
      if (uid == 0)
         return;
      sPending.what = replace ? Pending::ReplaceNode : Pending::AddNode;
      sPending.uid = uid;
   };
   return spec;
}

int PickModeNow() { return CanvasLink::Armed("v2d.addnode") ? 1 : CanvasLink::Armed("v2d.replace") ? 2 : 0; }

ImU32 Hex(unsigned rgb, float a)
{
   return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, (int)(std::clamp(a, 0.0f, 1.0f) * 255.0f));  // ui-audit-ok: mask (channel mask / bit packing, not a colour value)
}

GraphNode* DocGraphNode()
{
   if (GraphNode* chosen = sDocUid != 0 ? FindNodeByUid(sDocUid) : nullptr)
      if (dynamic_cast<Scene2DNode*>(chosen->node.get()) != nullptr)
         return chosen;
   for (GraphNode& gn : gNodes)
      if (dynamic_cast<Scene2DNode*>(gn.node.get()) != nullptr)
         return &gn;
   return nullptr;
}

Scene2DNode* FindDoc()
{
   GraphNode* gn = DocGraphNode();
   return gn != nullptr ? dynamic_cast<Scene2DNode*>(gn->node.get()) : nullptr;
}

// With two documents, the panel shows the one last selected on the canvas.

void FollowCanvasSelection()
{
   if (gEditor == nullptr)
      return;
   ed::EditorContext* prev = ed::GetCurrentEditor();
   ed::SetCurrentEditor(gEditor);
   static uint64_t sFollowed = 0;
   uint64_t selected = 0, anyNode = 0;
   for (GraphNode& gn : gNodes)
      if (ed::IsNodeSelected(gn.NodeId()))
      {
         anyNode = gn.uid;
         break;
      }
   (void)anyNode;
   for (GraphNode& gn : gNodes)
      if (dynamic_cast<Scene2DNode*>(gn.node.get()) != nullptr && ed::IsNodeSelected(gn.NodeId()))
      {
         selected = gn.uid;
         break;
      }
   if (selected != 0 && selected != sFollowed)
      sDocUid = selected;
   sFollowed = selected;
   ed::SetCurrentEditor(prev);
}

ImVec2 NodePos(const GraphNode& gn)
{
   ed::EditorContext* prev = ed::GetCurrentEditor();
   ed::SetCurrentEditor(gEditor);
   const ImVec2 at = gn.hiddenFromCanvas ? ImVec2(gn.spawnX, gn.spawnY) : ed::GetNodePosition(gn.NodeId());
   ed::SetCurrentEditor(prev);
   return at;
}

Scene2DNode* MakeDoc(float x, float y, const std::string& text)
{
   GraphNode* made = SpawnNode("Scene 2D", "Compositing", x, y);
   auto* doc = made != nullptr ? dynamic_cast<Scene2DNode*>(made->node.get()) : nullptr;
   if (doc == nullptr)
      return nullptr;
   if (!text.empty())
      doc->SetDocText(text);
   doc->Layers();
   doc->panelOnly = true;
   doc->Commit();
   made->hiddenFromCanvas = true;
   sDocUid = made->uid;
   sSel.clear();
   sNeedFit = true;
   return doc;
}

Scene2DNode* EnsureDoc(const GraphNode& near)
{
   if (Scene2DNode* d = FindDoc())
      return d;
   const ImVec2 at = NodePos(near);
   return MakeDoc(at.x + tok::view2d_ensure_doc_span, at.y, "");
}

bool Selected(int id) { return std::find(sSel.begin(), sSel.end(), id) != sSel.end(); }

Layer* Active(Scene2DNode* doc) { return sSel.empty() ? nullptr : doc->FindLayer(sSel.back()); }

std::string LayerName(const Layer& l)
{
   if (!l.name.empty())
      return l.name;
   if (l.kind == Kind::Group)
      return std::string(T("Group")) + " " + std::to_string(l.id);
   if (l.kind == Kind::Fill)
      return std::string(T("Fill")) + " " + std::to_string(l.id);
   if (l.kind == Kind::Adjust)
      return std::string(T(Scene2DNode::AdjName(l.adjType))) + " " + std::to_string(l.id);
   if (l.kind == Kind::Paint)
      return std::string(T("Layer")) + " " + std::to_string(l.id);
   if (l.kind == Kind::Vector)
      return std::string(T("Vector")) + " " + std::to_string(l.id);
   if (l.kind == Kind::Text)
   {
      bool cut = false;
      std::string first = Scene2DNode::TextName(l.text, 28, &cut);
      if (cut)
         first += "...";
      return first.empty() ? std::string(T("Text")) + " " + std::to_string(l.id) : first;
   }
   GraphNode* gn = FindNodeByUid(l.uid);
   return gn != nullptr ? gn->typeName + " " + std::to_string(gn->index) : std::string(T("source missing"));
}

// A layer's locks with its groups' locks: a locked group locks every layer in it (Photoshop).

// A document's text with its live selection dropped (saved selections stay): a duplicate starts with none.

std::string DocTextWithoutSelection(const std::string& text)
{
   std::string out;
   size_t at = 0;
   while (at < text.size())
   {
      size_t nl = text.find('\n', at);
      nl = nl == std::string::npos ? text.size() : nl + 1;
      if (text.compare(at, 4, "sel ") != 0)
         out.append(text, at, nl - at);
      at = nl;
   }
   return out;
}

// A lock chip's click. Locking image pixels clears the transparency lock and holds it off while on (Photoshop).

unsigned ToggledLock(unsigned lock, unsigned bit)
{
   if (bit == Scene2DNode::kLockAlpha && (lock & Scene2DNode::kLockPixels) != 0)
      return lock;
   lock ^= bit;
   if (bit == Scene2DNode::kLockPixels && (lock & Scene2DNode::kLockPixels) != 0)
      lock &= ~(unsigned)Scene2DNode::kLockAlpha;
   return lock;
}

int LockOf(Scene2DNode* doc, const Layer& l)
{
   int lock = l.lock;
   for (int p = l.parent, guard = 0; p != 0 && guard < 64; guard++)
   {
      const Layer* g = doc->FindLayer(p);
      if (g == nullptr)
         break;
      lock |= g->lock;
      p = g->parent;
   }
   return lock;
}

bool Movable(Scene2DNode* doc, const Layer& l) { return (LockOf(doc, l) & (Scene2DNode::kLockPosition | Scene2DNode::kLockAll)) == 0; }

// ---- view mapping ----------------------------------------------------

// Where the document's centre sits on screen.

ImVec2 DocCentre()
{
   return ImVec2((sViewMn.x + sViewMx.x) * 0.5f + sPan.x, (sViewMn.y + sViewMx.y) * 0.5f + sPan.y);
}

// The document's (0, 0) on screen when the view is upright (the rulers only draw then).

ImVec2 DocOrigin(Scene2DNode* doc)
{
   const ImVec2 c = DocCentre();
   return ImVec2(c.x - doc->Doc().w * sZoom * 0.5f, c.y - doc->Doc().h * sZoom * 0.5f);
}

// Draw-list callback: high bit set = nearest magnification for the texture, clear = back to linear.

void MagFilterCb(const ImDrawList*, const ImDrawCmd* cmd)
{
   const unsigned v = (unsigned)(intptr_t)cmd->UserCallbackData;
   glBindTexture(GL_TEXTURE_2D, v & 0x7FFFFFFFu);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (v & tok::view2d_nearest_filter_bit) ? GL_NEAREST : GL_LINEAR);  // ui-audit-ok: mask (bit packing: the nearest-filter flag bit on a texture id)
}

bool ViewTurned() { return std::fabs(sViewAngle) > 1e-4f; }

ImVec2 ToScreen(Scene2DNode* doc, float x, float y)
{
   const ImVec2 c = DocCentre();
   const float dx = (x - doc->Doc().w * 0.5f) * sZoom, dy = (y - doc->Doc().h * 0.5f) * sZoom;
   if (!ViewTurned())
      return ImVec2(c.x + dx, c.y + dy);
   const float co = std::cos(sViewAngle), si = std::sin(sViewAngle);
   return ImVec2(c.x + co * dx - si * dy, c.y + si * dx + co * dy);
}

// A screen-px step as a document-px step (the view's turn and zoom undone).

ImVec2 DocDelta(float sx, float sy)
{
   const float co = std::cos(sViewAngle), si = std::sin(sViewAngle);
   return ImVec2((co * sx + si * sy) / sZoom, (-si * sx + co * sy) / sZoom);
}

ImVec2 ToDoc(Scene2DNode* doc, ImVec2 s)
{
   const ImVec2 c = DocCentre();
   const ImVec2 d = DocDelta(s.x - c.x, s.y - c.y);
   return ImVec2(d.x + doc->Doc().w * 0.5f, d.y + doc->Doc().h * 0.5f);
}

// A document-space box drawn on screen (it turns with the view).

void DocRect(Scene2DNode* doc, float x0, float y0, float x1, float y1, ImVec2 q[4])
{
   q[0] = ToScreen(doc, x0, y0);
   q[1] = ToScreen(doc, x1, y0);
   q[2] = ToScreen(doc, x1, y1);
   q[3] = ToScreen(doc, x0, y1);
}

void AddDocRect(ImDrawList* dl, Scene2DNode* doc, float x0, float y0, float x1, float y1, ImU32 col, float thick)
{
   ImVec2 q[4];
   DocRect(doc, x0, y0, x1, y1, q);
   // ui-content-begin: 2D canvas: the document frame
   dl->AddPolyline(q, tok::view2d_line_num_points_md, col, ImDrawFlags_Closed, thick);
   // ui-content-end
}

// Turn the view by `rad` about a screen point (the document centre when it is the pivot).

void TurnViewAbout(Scene2DNode* doc, float rad, ImVec2 at)
{
   const ImVec2 before = ToDoc(doc, at);
   sViewAngle = std::remainder(sViewAngle + rad, 6.2831853f);
   const ImVec2 after = ToScreen(doc, before.x, before.y);
   sPan.x += at.x - after.x;
   sPan.y += at.y - after.y;
}

// Within 3 degrees of a multiple of 15 the turn settles on it, so upright is easy to find again.

float SnapViewAngle(float a)
{
   const float step = 15.0f * 3.14159265f / 180.0f, k = std::round(a / step) * step;
   return std::fabs(a - k) < 3.0f * 3.14159265f / 180.0f ? k : a;
}

void FitView(Scene2DNode* doc)
{
   const float vw = std::max(40.0f, sViewMx.x - sViewMn.x - tok::view2d_fit_view_span), vh = std::max(40.0f, sViewMx.y - sViewMn.y - tok::view2d_fit_view_span);
   // A turned document fits by its turned box.
   const float co = std::fabs(std::cos(sViewAngle)), si = std::fabs(std::sin(sViewAngle));
   const float bw = co * doc->Doc().w + si * doc->Doc().h, bh = si * doc->Doc().w + co * doc->Doc().h;
   sZoom = std::clamp(std::min(vw / std::max(1.0f, bw), vh / std::max(1.0f, bh)), 0.01f, kZoomMax);
   sPan = ImVec2(0, 0);
}

void ZoomAt(Scene2DNode* doc, float ratio, ImVec2 at)
{
   const ImVec2 before = ToDoc(doc, at);
   sZoom = std::clamp(sZoom * ratio, 0.01f, kZoomMax);
   const ImVec2 after = ToScreen(doc, before.x, before.y);
   sPan.x += at.x - after.x;
   sPan.y += at.y - after.y;
}

// ---- geometry --------------------------------------------------------

void Apply(const float m[6], float x, float y, float& ox, float& oy)
{
   ox = m[0] * x + m[1] * y + m[2];
   oy = m[3] * x + m[4] * y + m[5];
}

void InverseOf(const float m[6], float out[6])
{
   const float det = m[0] * m[4] - m[1] * m[3];
   const float id = std::fabs(det) > 1e-12f ? 1.0f / det : 0.0f;
   out[0] = m[4] * id;
   out[1] = -m[1] * id;
   out[3] = -m[3] * id;
   out[4] = m[0] * id;
   out[2] = -(out[0] * m[2] + out[1] * m[5]);
   out[5] = -(out[3] * m[2] + out[4] * m[5]);
}

bool InQuad(const float c[8], ImVec2 p)
{
   int sign = 0;
   for (int i = 0; i < 4; i++)
   {
      const int j = (i + 1) % 4;
      const float cr = (c[j * 2] - c[i * 2]) * (p.y - c[i * 2 + 1]) - (c[j * 2 + 1] - c[i * 2 + 1]) * (p.x - c[i * 2]);
      const int s = cr > 0 ? 1 : cr < 0 ? -1 : 0;
      if (s != 0)
      {
         if (sign != 0 && s != sign)
            return false;
         sign = s;
      }
   }
   return true;
}

// The topmost shown, unlocked node or fill layer under a document point.

int HitLayer(Scene2DNode* doc, ImVec2 p)
{
   std::vector<Layer>& layers = doc->Layers();
   for (int i = (int)layers.size() - 1; i >= 0; i--)
   {
      const Layer& l = layers[i];
      if ((l.kind != Kind::Node && l.kind != Kind::Paint && l.kind != Kind::Vector && l.kind != Kind::Text) || !doc->Shown(l) ||
          (LockOf(doc, l) & Scene2DNode::kLockAll) != 0)
         continue;
      if (l.kind == Kind::Vector)
      {
         // Only where the layer has items, not its whole document-sized box.
         float bx = 0, by = 0;
         doc->DocToBox(l, p.x, p.y, bx, by);
         for (const Scene2DNode::Shape& s : l.shapes)
         {
            float lo[2], hi[2];
            if (Scene2DNode::ShapeBounds(s, lo, hi) && bx >= lo[0] && bx <= hi[0] && by >= lo[1] && by <= hi[1] &&
                (s.type == Scene2DNode::Shape::kSvg || Scene2DNode::ShapeHit(s, bx, by, 2.0f)))
               return l.id;
         }
         continue;
      }
      float c[8];
      doc->Corners(l, c);
      if (!InQuad(c, p))
         continue;
      // Inside the box is not enough: a painted layer counts where it has paint, an object where the ray meets it.
      if (l.kind == Kind::Paint && l.pw > 0 && !l.tiles.empty())
      {
         float bx = 0, by = 0, bw = 1, bh = 1;
         doc->DocToBox(l, p.x, p.y, bx, by);
         doc->LayerBox(l, bw, bh);
         const int kT = 256;   // TileStore::kTile
         const int cols = (l.pw + kT - 1) / kT;
         const int tx = std::clamp((int)(bx * l.pw / bw) / kT, 0, cols - 1);
         const int ty = std::clamp((int)((l.ph - by * l.ph / bh)) / kT, 0, (int)(l.tiles.size() / cols) - 1);
         const size_t idx = (size_t)ty * cols + tx;
         if (idx < l.tiles.size() && l.tiles[idx] == "-" && !(doc->Painting() && doc->PaintingLayer() == l.id))
            continue;
      }
      else if (l.kind == Kind::Node && doc->CanSurfacePaint(l.id))
      {
         Scene2DNode::SurfacePoint sp;
         if (!doc->SurfaceAt(l.id, p.x, p.y, sp) && doc->HasGeometryView(l.id))
            continue;
      }
      return l.id;
   }
   return 0;
}

// What a layer marquee touches, in document px: a painted layer only where it has paint (as the click hit), the

// rest by their corners. False when the layer has nothing to pick.

bool PickBox(Scene2DNode* doc, const Layer& l, float lo[2], float hi[2])
{
   lo[0] = lo[1] = 1e30f;
   hi[0] = hi[1] = -1e30f;
   auto grow = [&](float x, float y) {
      lo[0] = std::min(lo[0], x); lo[1] = std::min(lo[1], y);
      hi[0] = std::max(hi[0], x); hi[1] = std::max(hi[1], y);
   };
   if (l.kind == Kind::Paint && l.pw > 0 && !l.tiles.empty())
   {
      float bw = 1, bh = 1;
      doc->LayerBox(l, bw, bh);
      const int kT = 256;   // TileStore::kTile
      const int cols = (l.pw + kT - 1) / kT;
      bool any = false;
      for (size_t i = 0; i < l.tiles.size(); i++)
      {
         if (l.tiles[i] == "-")
            continue;
         any = true;
         const int tx = (int)(i % cols), ty = (int)(i / cols);
         const float bx0 = tx * kT * bw / l.pw, bx1 = std::min((float)l.pw, (float)(tx + 1) * kT) * bw / l.pw;
         const float by0 = std::max(0.0f, (float)(l.ph - (ty + 1) * kT)) * bh / l.ph, by1 = (float)(l.ph - ty * kT) * bh / l.ph;
         for (float bx : { bx0, bx1 })
            for (float by : { by0, by1 })
            {
               float x = 0, y = 0;
               doc->BoxToDoc(l, bx, by, x, y);
               grow(x, y);
            }
      }
      return any;
   }
   float c[8];
   doc->Corners(l, c);
   for (int i = 0; i < 4; i++)
      grow(c[i * 2], c[i * 2 + 1]);
   return true;
}

// Layer marquee: every pickable layer the rectangle a..b (document px) touches joins the selection; without add the

// selection starts empty.

void MarqueeLayers(Scene2DNode* doc, ImVec2 a, ImVec2 b, bool add)
{
   if (!add)
      sSel.clear();
   const float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x);
   const float y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
   for (const Layer& l : doc->Layers())
   {
      if (l.kind == Kind::Group || l.kind == Kind::Fill || l.kind == Kind::Adjust || !doc->Shown(l) ||
          (LockOf(doc, l) & Scene2DNode::kLockAll) != 0)
         continue;
      float lo[2], hi[2];
      if (PickBox(doc, l, lo, hi) && hi[0] >= x0 && lo[0] <= x1 && hi[1] >= y0 && lo[1] <= y1 && !Selected(l.id))
         sSel.push_back(l.id);
   }
}

// The selection's bounds in document px.

bool SelBounds(Scene2DNode* doc, float lo[2], float hi[2])
{
   bool any = false;
   lo[0] = lo[1] = 1e30f;
   hi[0] = hi[1] = -1e30f;
   for (int id : sSel)
   {
      float a[2], b[2];
      if (!doc->Bounds(id, a, b))
         continue;
      lo[0] = std::min(lo[0], a[0]);
      lo[1] = std::min(lo[1], a[1]);
      hi[0] = std::max(hi[0], b[0]);
      hi[1] = std::max(hi[1], b[1]);
      any = true;
   }
   return any;
}

// The layers that move with the selection: a group moves everything in it.

// Link Layers toggles (two or more selected, or a selection already in one group); Select Linked Layers needs a

// linked layer in the selection.

bool LinkedSelection(Scene2DNode* doc)
{
   uint64_t g = 0;
   bool same = !sSel.empty();
   for (int id : sSel)
   {
      const Layer* l = doc->FindLayer(id);
      const uint64_t k = l != nullptr ? l->link : 0;
      same = same && k != 0 && (g == 0 || k == g);
      g = k;
   }
   return same;
}

void LinkItems(Scene2DNode* doc)
{
   const bool linked = LinkedSelection(doc);
   if (MenuParts::Item(linked ? T("Unlink Layers") : T("Link Layers"), nullptr, false, sSel.size() > 1 || linked))
      sPending.what = Pending::LinkLayers;
   if (MenuParts::Item(T("Select Linked Layers"), nullptr, false, !doc->LinkedWith(sSel).empty()))
      sPending.what = Pending::SelectLinked;
}

// Select Linked Layers: the selection becomes every layer linked to it, in stack order; a linked active layer

// stays active, else the top one is. No history step (a selection is not an edit). False when nothing is linked.

bool SelectLinked(Scene2DNode* doc)
{
   std::vector<int> all = doc->LinkedWith(sSel);
   if (all.empty())
      return false;
   const int active = sSel.empty() ? 0 : sSel.back();
   if (std::find(all.begin(), all.end(), active) != all.end())
   {
      all.erase(std::find(all.begin(), all.end(), active));
      all.push_back(active);
   }
   sSel = all;
   return true;
}

// Link / Unlink as one history step; a repeat that changes nothing leaves no step.

bool LinkSelected(Scene2DNode* doc, int want)
{
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint(want == 0 || (want < 0 && LinkedSelection(doc)) ? "Unlink layers" : "Link layers");
   bool changed = false;
   const bool linked = doc->LinkLayers(sSel, want, &changed);
   if (!changed)
      RollbackUndoTo(undo0);
   else
      sDirty = true;
   return linked;
}

std::vector<int> MovingIds(Scene2DNode* doc)
{
   // Linked layers move and transform with the selection (Photoshop Link Layers).
   std::vector<int> picked = sSel;
   for (int id : doc->LinkedWith(sSel))
      if (!Selected(id))
         picked.push_back(id);
   std::vector<int> out;
   for (const Layer& l : doc->Layers())
   {
      if (l.kind == Kind::Group || !Movable(doc, l))
         continue;
      for (int id : picked)
         if (doc->IsInside(l.id, id))
         {
            out.push_back(l.id);
            break;
         }
   }
   return out;
}

// ---- edits -----------------------------------------------------------

void Touch() { sDirty = true; }

void PruneSelection(Scene2DNode* doc)
{
   sSel.erase(std::remove_if(sSel.begin(), sSel.end(), [&](int id) { return doc->FindLayer(id) == nullptr; }), sSel.end());
}

void SelectOnly(int id)
{
   sSel.clear();
   if (id != 0)
      sSel.push_back(id);
}

// ---- the target rule (internal/plans/2d-view/tool-layer-matrix.md) ------------------------------

// A tool acts on the active layer when it has ink where the tool works, else on the topmost shown, unlocked layer

// that does (Photoshop's Auto-Select, Layer mode), which then becomes active and shows in Layers.

bool InkKind(const Layer& l) { return l.kind == Kind::Paint || l.kind == Kind::Node || l.kind == Kind::Text || l.kind == Kind::Vector; }

// One layer's own picture, document size, rows top-down: read back once per frame per layer.

const std::vector<uint8_t>* LayerInk(Scene2DNode* doc, int id)
{
   struct Entry { int id; int frame; std::vector<uint8_t> rgba; };
   static std::vector<Entry> cache;
   static int sInkFrame = 1 << 21;
   const int now = ImGui::GetFrameCount();
   for (Entry& e : cache)
      if (e.id == id && e.frame == now)
         return e.rgba.empty() ? nullptr : &e.rgba;
   cache.erase(std::remove_if(cache.begin(), cache.end(), [&](const Entry& e) { return e.frame != now || e.id == id; }), cache.end());
   Entry e{ id, now, {} };
   if (!doc->RenderLayerAlone(id, ++sInkFrame, e.rgba) || e.rgba.size() != (size_t)doc->Doc().w * doc->Doc().h * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
      e.rgba.clear();
   cache.push_back(std::move(e));
   return cache.back().rgba.empty() ? nullptr : &cache.back().rgba;
}

// Any pixel with alpha in [lo, hi] (document px) of this layer's own picture.

bool InkIn(Scene2DNode* doc, const Layer& l, float lo[2], float hi[2])
{
   if (!InkKind(l) || !doc->Shown(l) || (LockOf(doc, l) & Scene2DNode::kLockAll) != 0)
      return false;
   // Cheap rejects before reading pixels back: an empty paint layer, a vector layer with no shape near.
   if (l.kind == Kind::Paint && std::all_of(l.tiles.begin(), l.tiles.end(), [](const std::string& k) { return k == "-"; }))
      return false;
   if (l.kind == Kind::Vector && l.shapes.empty())
      return false;
   const std::vector<uint8_t>* px = LayerInk(doc, l.id);
   if (px == nullptr)
      return false;
   const int w = doc->Doc().w, h = doc->Doc().h;
   const int x0 = std::clamp((int)std::floor(lo[0]), 0, w - 1), x1 = std::clamp((int)std::ceil(hi[0]), 0, w - 1);
   const int y0 = std::clamp((int)std::floor(lo[1]), 0, h - 1), y1 = std::clamp((int)std::ceil(hi[1]), 0, h - 1);
   // A big box is sampled on a grid (about 200 x 200 probes): a stroke thinner than the step can be missed.
   const int step = std::max(1, std::max(x1 - x0, y1 - y0) / tok::view2d_ink_in_ratio);
   for (int y = y0; y <= y1; y += step)
      for (int x = x0; x <= x1; x += step)
         if ((*px)[((size_t)y * w + x) * 4 + 3] > 8)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
            return true;
   return false;
}

// The target rule for a point (lo == hi) or a box. Returns the layer acted on (0 = none) and makes it active.

int ToolTarget(Scene2DNode* doc, float lo[2], float hi[2])
{
   // Topmost first, as Photoshop's Auto-Select: a marquee round the "e" of a word over a photo picks the word even
   // while the photo is active.
   Layer* a = Active(doc);
   const std::vector<Layer>& ls = doc->Layers();
   for (int i = (int)ls.size() - 1; i >= 0; i--)
      if (InkIn(doc, ls[i], lo, hi))
      {
         const int id = ls[i].id;
         if (sTextEdit != 0 && sTextEdit != id)
            sTextEdit = 0;
         SelectOnly(id);
         return id;
      }
   return a != nullptr ? a->id : 0;
}

int ToolTargetAt(Scene2DNode* doc, ImVec2 p)
{
   float lo[2] = { p.x, p.y }, hi[2] = { p.x, p.y };
   return ToolTarget(doc, lo, hi);
}

// A new selection picks the layer it covers.

void TargetSelection(Scene2DNode* doc)
{
   float lo[2], hi[2];
   if (!doc->quickMask && doc->HasSelection() && doc->SelectionBounds(lo, hi))
      ToolTarget(doc, lo, hi);
}

void ToggleSel(int id)
{
   auto it = std::find(sSel.begin(), sSel.end(), id);
   if (it != sSel.end())
      sSel.erase(it);
   else
      sSel.push_back(id);
}

void Nudge(Scene2DNode* doc, float dx, float dy)
{
   // With a marquee on a paint layer the arrows move the selected pixels, as a drag does (Photoshop;
   // PhotoCraft nudging_away_and_back_keeps_the_moved_pixels_selection). It goes down at the frame's end.
   if (CanLift(doc))
   {
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint("Nudge selection");
      if (!LiftSelection(doc))
         RollbackUndoTo(undo0);
      else
      {
         if (Layer* f = doc->FindLayer(sSel.front()))
         {
            f->x += dx;
            f->y += dy;
         }
         Touch();
         return;
      }
   }
   std::vector<int> ids = MovingIds(doc);
   if (ids.empty())
      return;
   PushUndoCheckpoint("Nudge in 2D View");
   for (int id : ids)
      if (Layer* l = doc->FindLayer(id))
      {
         l->x += dx;
         l->y += dy;
      }
   Touch();
}

// Bring Forward / to Front need a layer above the active one; Send Backward / to Back one below.

bool CanRestack(Scene2DNode* doc, int how)   // 0 down, 1 up, 2 bottom, 3 top
   {
      Layer* a = Active(doc);
      if (a == nullptr)
         return false;
      std::vector<int> sibs = doc->ChildrenOf(a->parent);
      const int at = (int)(std::find(sibs.begin(), sibs.end(), a->id) - sibs.begin());
      return (how == 0 || how == 2) ? at > 0 && at < (int)sibs.size() : at + 1 < (int)sibs.size();
   }

void Restack(Scene2DNode* doc, int how)   // 0 down, 1 up, 2 bottom, 3 top
   {
      Layer* a = Active(doc);
      if (a == nullptr)
         return;
      std::vector<int> sibs = doc->ChildrenOf(a->parent);
      const int at = (int)(std::find(sibs.begin(), sibs.end(), a->id) - sibs.begin());
      int target = -1;
      bool below = false;
      if (how == 0 && at > 0) { target = sibs[at - 1]; below = true; }
      else if (how == 1 && at + 1 < (int)sibs.size()) { target = sibs[at + 1]; below = false; }
      else if (how == 2 && at > 0) { target = sibs.front(); below = true; }
      else if (how == 3 && at + 1 < (int)sibs.size()) { target = sibs.back(); below = false; }
      if (target < 0)
         return;
      PushUndoCheckpoint("Move layer");
      doc->MoveLayer(a->id, target, below);
   }

// What Align and Distribute measure: a shape layer's drawn shapes and a paint layer's painted pixels (Photoshop

// aligns on content, not the canvas-sized layer box; a blank paint layer has nothing to line up); any other

// layer its box.

bool ContentBounds(Scene2DNode* doc, int id, float lo[2], float hi[2])
{
   const Layer* l = doc->FindLayer(id);
   if (l == nullptr)
      return false;
   if (l->kind == Kind::Paint)
   {
      float r[4], c[8];
      if (!ContentRect(doc, *l, r))
         return false;
      ContentCorners(doc, *l, c);
      lo[0] = std::min({ c[0], c[2], c[4], c[6] }), hi[0] = std::max({ c[0], c[2], c[4], c[6] });
      lo[1] = std::min({ c[1], c[3], c[5], c[7] }), hi[1] = std::max({ c[1], c[3], c[5], c[7] });
      return true;
   }
   if (l->kind != Kind::Vector || l->shapes.empty())
   {
      // A pixel or node layer's box is the whole canvas: measure what it shows (empty pixels left out), so a
      // painted square aligns on the square. A group, or a layer showing nothing, keeps its box.
      static int sAlignFrame = 1 << 27;
      if (l->kind != Kind::Group && doc->VisibleBounds({ id }, ++sAlignFrame, lo, hi))
         return true;
      return doc->Bounds(id, lo, hi);
   }
   lo[0] = lo[1] = std::numeric_limits<float>::max();
   hi[0] = hi[1] = -std::numeric_limits<float>::max();
   bool any = false;
   for (const Scene2DNode::Shape& sh : l->shapes)
   {
      float a[2], b[2];
      if (!Scene2DNode::ShapeBounds(sh, a, b))
         continue;
      const float bx[4] = { a[0], b[0], b[0], a[0] }, by[4] = { a[1], a[1], b[1], b[1] };
      for (int k = 0; k < 4; k++)
      {
         float x = 0, y = 0;
         doc->BoxToDoc(*l, bx[k], by[k], x, y);
         lo[0] = std::min(lo[0], x), lo[1] = std::min(lo[1], y);
         hi[0] = std::max(hi[0], x), hi[1] = std::max(hi[1], y);
      }
      any = true;
   }
   return any || doc->Bounds(id, lo, hi);
}

// The box Align lines up on, and the layer that must not move (key object), 0 for none.

bool AlignTarget(Scene2DNode* doc, float lo[2], float hi[2], int& key)
{
   key = 0;
   lo[0] = lo[1] = 0.0f;
   hi[0] = (float)doc->Doc().w, hi[1] = (float)doc->Doc().h;
   if (sAlignTo == 1)
      return true;
   if (sAlignTo == 2 && sSel.size() > 1)
   {
      key = sSel.back();
      return ContentBounds(doc, key, lo, hi);
   }
   if (doc->HasSelection() && doc->SelectionBounds(lo, hi))
      return true;
   if (sSel.size() > 1)
   {
      lo[0] = lo[1] = std::numeric_limits<float>::max();
      hi[0] = hi[1] = -std::numeric_limits<float>::max();
      for (int id : sSel)
      {
         float a[2], b[2];
         if (ContentBounds(doc, id, a, b))
            lo[0] = std::min(lo[0], a[0]), lo[1] = std::min(lo[1], a[1]), hi[0] = std::max(hi[0], b[0]), hi[1] = std::max(hi[1], b[1]);
      }
   }
   return true;
}

void MoveLayerBy(Scene2DNode* doc, int id, float dx, float dy)
{
   for (Layer& l : doc->Layers())
      if (l.kind != Kind::Group && Movable(doc, l) && doc->IsInside(l.id, id))
         l.x += dx, l.y += dy;
}

// align: 0 left, 1 centre, 2 right, 3 top, 4 middle, 5 bottom.

void Align(Scene2DNode* doc, int how)
{
   if (sSel.empty())
      return;
   float lo[2], hi[2];
   int key = 0;
   if (!AlignTarget(doc, lo, hi, key))
      return;
   PushUndoCheckpoint("Align in 2D View");
   const int axis = how < 3 ? 0 : 1;
   const int side = how % 3;
   for (int id : sSel)
   {
      float a[2], b[2];
      if (id == key || !ContentBounds(doc, id, a, b))
         continue;
      const float want = side == 0 ? lo[axis] : side == 1 ? (lo[axis] + hi[axis]) * 0.5f : hi[axis];
      const float have = side == 0 ? a[axis] : side == 1 ? (a[axis] + b[axis]) * 0.5f : b[axis];
      const float d = want - have;
      MoveLayerBy(doc, id, axis == 0 ? d : 0.0f, axis == 1 ? d : 0.0f);
   }
   Touch();
}

// Distribute (PhotoCraft layer_multi_cmds/align.rs): kinds 0..5 step one edge or centre evenly (left, horizontal

// centres, right, top, vertical centres, bottom), the outer two staying; 6 horizontally / 7 vertically make the

// gaps between neighbours equal. With a key object, spacing puts sDistSpacing px between neighbours and the key

// object stays where it is.

void Distribute(Scene2DNode* doc, int kind)
{
   struct It { int id; float lo, hi; };
   const bool spacing = kind >= kDistHSpace;
   const int axis = spacing ? kind - kDistHSpace : kind < kDistTop ? 0 : 1;
   const int side = spacing ? 0 : kind % kDistTop;
   std::vector<It> items;
   for (int id : sSel)
   {
      float a[2], b[2];
      if (ContentBounds(doc, id, a, b))
         items.push_back({ id, a[axis], b[axis] });
   }
   const int key = sAlignTo == 2 && !sSel.empty() ? sSel.back() : 0;
   const bool fixed = spacing && key != 0;
   if (items.size() < (fixed ? 2u : (size_t)tok::view2d_distribute_limit))
      return;
   auto edge = [&](const It& t) { return side == 0 ? t.lo : side == 1 ? (t.lo + t.hi) * 0.5f : t.hi; };
   if (spacing)
      std::stable_sort(items.begin(), items.end(), [](const It& p, const It& q) { return p.lo + p.hi < q.lo + q.hi; });
   else
      std::stable_sort(items.begin(), items.end(), [&](const It& p, const It& q) { return edge(p) < edge(q); });
   const size_t n = items.size();
   std::vector<float> want(n);
   if (fixed)
   {
      // The key object stays; neighbours step out from it with the asked gap.
      size_t k = 0;
      while (k < n && items[k].id != key)
         k++;
      if (k == n)
         return;
      want[k] = items[k].lo;
      for (size_t i = k + 1; i < n; i++)
         want[i] = want[i - 1] + (items[i - 1].hi - items[i - 1].lo) + sDistSpacing;
      for (size_t i = k; i-- > 0;)
         want[i] = want[i + 1] - sDistSpacing - (items[i].hi - items[i].lo);
   }
   else if (spacing)
   {
      float total = 0.0f;
      for (const It& t : items)
         total += t.hi - t.lo;
      const float gap = (items.back().hi - items.front().lo - total) / (float)(n - 1);
      float cur = items.front().lo;
      for (size_t i = 0; i < n; i++)
      {
         want[i] = cur;
         cur += (items[i].hi - items[i].lo) + gap;
      }
   }
   else
   {
      const float first = edge(items.front()), last = edge(items.back());
      for (size_t i = 0; i < n; i++)
         want[i] = first + (last - first) * (float)i / (float)(n - 1);
   }
   PushUndoCheckpoint("Distribute in 2D View");
   for (size_t i = 0; i < n; i++)
   {
      const float d = want[i] - (spacing ? items[i].lo : edge(items[i]));
      if (d != 0.0f)
         MoveLayerBy(doc, items[i].id, axis == 0 ? d : 0.0f, axis == 1 ? d : 0.0f);
   }
   Touch();
}

void DeleteSelected(Scene2DNode* doc)
{
   if (sSel.empty())
      return;
   PushUndoCheckpoint("Delete layer");
   for (int id : std::vector<int>(sSel))
      if (const Layer* l = doc->FindLayer(id))
      {
         // A deleted clip base releases the layers clipped to it (Photoshop), not hands them to the next one down.
         if (!l->clip)
         {
            const std::vector<int> kids = doc->ChildrenOf(l->parent);
            for (auto it = std::find(kids.begin(), kids.end(), id) + 1; it < kids.end(); ++it)
            {
               Layer* up = doc->FindLayer(*it);
               if (up == nullptr || !up->clip)
                  break;
               if (std::find(sSel.begin(), sSel.end(), *it) == sSel.end())
                  up->clip = false;
            }
         }
         doc->RemoveLayer(id);
      }
   sSel.clear();
}

// A new layer goes above the active one; with an open group active it goes inside the group, on top

// (Photoshop). AddLayer already places it past the group's children, so only its parent changes.

int NewAbove(Scene2DNode* doc)
{
   const Layer* a = Active(doc);
   return a != nullptr ? a->id : 0;
}

// Call right after a layer was added above NewAbove(doc), before the active layer changes.

Layer& PlaceNew(Scene2DNode* doc, int id)
{
   const Layer* a = Active(doc);
   const int into = a != nullptr && a->kind == Kind::Group && a->open ? a->id : 0;
   if (into != 0)
      doc->FindLayer(id)->parent = into;
   // It joins the clip group it lands in: clipped when the layer just above its slot is (Photoshop; PhotoCraft
   // new_layer_joins_the_group_it_lands_in: "B C*" with C active gives "B C* N").
   const std::vector<int> kids = doc->ChildrenOf(doc->FindLayer(id)->parent);
   const auto at = std::find(kids.begin(), kids.end(), id) - kids.begin();
   const Layer* over = at + 1 < (long)kids.size() ? doc->FindLayer(kids[at + 1]) : nullptr;
   Layer& l = *doc->FindLayer(id);
   l.clip = over != nullptr && over->clip;
   return l;
}

Layer& NewLayerAt(Scene2DNode* doc, Kind kind, uint64_t uid)
{
   return PlaceNew(doc, doc->AddLayer(kind, uid, NewAbove(doc)).id);
}

void AddPaint(Scene2DNode* doc)
{
   PushUndoCheckpoint("New layer");
   const int id = NewLayerAt(doc, Kind::Paint, 0).id;
   doc->Commit();
   SelectOnly(id);
}

void AddFill(Scene2DNode* doc)
{
   PushUndoCheckpoint("New fill layer");
   const int id = NewLayerAt(doc, Kind::Fill, 0).id;
   doc->Commit();
   // A marquee masks the new fill to it, as it does a new adjustment (Photoshop).
   if (doc->HasSelection() && !doc->quickMask && doc->MaskFromSelection(id))
      doc->Deselect();   // the selection went into the mask: it is dropped (Photoshop, PhotoCraft #1250)
   else if (Scene2DNode::sDefaultFillMasks)
      doc->AddPixelMask(id);   // Use Default Masks on Fill Layers: an all-shown mask to paint into
   SelectOnly(id);
}

void AddAdjust(Scene2DNode* doc, int type)
{
   PushUndoCheckpoint("New adjustment layer");
   Layer& l = NewLayerAt(doc, Kind::Adjust, 0);
   l.adjType = std::clamp(type, 0, Scene2DNode::kAdjCount - 1);
   l.adjAmt = l.adjTo = Scene2DNode::AdjDefault(l.adjType);
   if (l.adjType == Scene2DNode::kAdjGradientMap)
   {
      const float a0[4] = { 0.05f, 0.1f, 0.35f, 1.0f }, b0[4] = { 1.0f, 0.85f, 0.4f, 1.0f };
      std::copy(a0, a0 + 4, l.colorA);
      std::copy(b0, b0 + 4, l.colorB);
   }
   const int id = l.id;
   doc->Commit();
   if (doc->HasSelection() && !doc->quickMask && doc->MaskFromSelection(id))
      doc->Deselect();   // the selection went into the mask: it is dropped (Photoshop, PhotoCraft #1250)
   SelectOnly(id);
}

// True when `candidate` already reads from `doc` (directly or through canvas cables / other Scene2D documents),

// so adding `candidate` back into `doc` as a layer or mask would create a feedback loop.

bool WouldCreateDocCycle(const Scene2DNode* doc, INode* candidate)
{
   if (doc == nullptr || candidate == nullptr)
      return false;
   if (candidate == doc)
      return true;
   std::vector<INode*> stack{ candidate };
   std::set<INode*> visited;
   while (!stack.empty())
   {
      INode* cur = stack.back();
      stack.pop_back();
      if (cur == nullptr || !visited.insert(cur).second)
         continue;
      if (cur == doc)
         return true;
      if (auto* s2 = dynamic_cast<Scene2DNode*>(cur))
      {
         for (const auto& lay : s2->Layers())
         {
            if (lay.uid != 0)
               if (GraphNode* u = FindNodeByUid(lay.uid))
                  stack.push_back(u->node.get());
            if (lay.maskUid != 0)
               if (GraphNode* u = FindNodeByUid(lay.maskUid))
                  stack.push_back(u->node.get());
            if (lay.effMaskUid != 0)
               if (GraphNode* u = FindNodeByUid(lay.effMaskUid))
                  stack.push_back(u->node.get());
            for (const auto& ef : lay.effects)
               if (ef.uid != 0)
                  if (GraphNode* u = FindNodeByUid(ef.uid))
                     stack.push_back(u->node.get());
         }
         continue;
      }
      GraphNode* curGn = nullptr;
      for (GraphNode& gn : gNodes)
         if (gn.node.get() == cur)
         {
            curGn = &gn;
            break;
         }
      if (curGn == nullptr)
         continue;
      const int nIn = InputCountFor(*curGn);
      for (int slot = 0; slot < nIn; slot++)
      {
         if (ImageCable* ic = CableFor(*curGn, slot))
            if (INode* src = ic->GetSource())
               stack.push_back(src);
         if (IGeometrySource** field = cur->GeometryInputSlot(slot))
            if (*field != nullptr)
               if (INode* src = dynamic_cast<INode*>(*field))
                  stack.push_back(src);
      }
   }
   return false;
}

// A canvas node as a layer, centred at a document point (the middle when null).

int AddNodeLayer(Scene2DNode* doc, uint64_t uid, const ImVec2* at)
{
   GraphNode* gn = FindNodeByUid(uid);
   if (gn == nullptr || !View2DCanAdd(*gn))
      return 0;
   if (WouldCreateDocCycle(doc, gn->node.get()))
   {
      Notices::Post(Notices::Level::Warning, "view2d.cycle", T("Can't add layer"),
                    T("That node already reads from this 2D Document (would create a feedback loop)."));
      return 0;
   }
   Layer& l = NewLayerAt(doc, Kind::Node, uid);
   l.is3d = Is3DNode(gn->node.get());
   if (at != nullptr)
   {
      l.x = at->x;
      l.y = at->y;
   }
   const int id = l.id;
   doc->Commit();
   SelectOnly(id);
   return id;
}

// Swap a node layer's source and keep everything else: transform, 3D pose, mask, blend, effects.

bool ReplaceSource(Scene2DNode* doc, int id, uint64_t uid)
{
   Layer* l = doc->FindLayer(id);
   GraphNode* gn = FindNodeByUid(uid);
   if (l == nullptr || l->kind != Kind::Node || gn == nullptr || !View2DCanAdd(*gn) || gn->node.get() == doc || l->uid == uid)
      return false;
   if (WouldCreateDocCycle(doc, gn->node.get()))
   {
      Notices::Post(Notices::Level::Warning, "view2d.cycle", T("Can't replace layer"),
                    T("That node already reads from this 2D Document (would create a feedback loop)."));
      return false;
   }
   l->uid = uid;
   doc->Commit();
   return true;
}

// "From canvas": every node that can be a layer, the one in use ticked.

void NodeChoiceMenu(const char* label, Scene2DNode* doc, Pending::What what, uint64_t current)
{
   if (!MenuParts::SubMenu(label, true))
      return;
   bool any = false;
   for (GraphNode& gn : gNodes)
   {
      if (gn.node.get() == doc || !View2DCanAdd(gn) || WouldCreateDocCycle(doc, gn.node.get()))
         continue;
      any = true;
      const std::string name = gn.typeName + " " + std::to_string(gn.index) + "##n" + std::to_string(gn.uid);
      if (MenuParts::Item(name.c_str(), nullptr, gn.uid == current))
      {
         sPending.what = what;
         sPending.uid = gn.uid;
      }
   }
   if (!any)
      ImGui::TextDisabled("%s", T("No fitting nodes"));
   ImGui::EndMenu();
}
} // namespace app::v2d
