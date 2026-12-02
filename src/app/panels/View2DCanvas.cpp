// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
bool DrawScreenAnts(ImDrawList* dl, Scene2DNode* doc)
{
   if (sZoom < 1.5f || doc->quickMask || doc->SelectionStrokeLive())
      return false;
   const auto& d = doc->Doc();
   const std::vector<uint8_t>& sel = doc->SelectionPixels();
   if (sel.size() != (size_t)d.w * d.h)
      return false;
   const ImVec2 c0 = ToDoc(doc, sViewMn), c1 = ToDoc(doc, sViewMx), c2 = ToDoc(doc, ImVec2(sViewMn.x, sViewMx.y)),
                c3 = ToDoc(doc, ImVec2(sViewMx.x, sViewMn.y));
   const int x0 = std::max(0, (int)std::floor(std::min({ c0.x, c1.x, c2.x, c3.x })) - 1);
   const int x1 = std::min(d.w, (int)std::ceil(std::max({ c0.x, c1.x, c2.x, c3.x })) + 1);
   const int y0 = std::max(0, (int)std::floor(std::min({ c0.y, c1.y, c2.y, c3.y })) - 1);
   const int y1 = std::min(d.h, (int)std::ceil(std::max({ c0.y, c1.y, c2.y, c3.y })) + 1);
   if (x1 <= x0 || y1 <= y0)
      return true;
   // in(x, y): document px, y from the top; outside the document counts as unselected.
   auto in = [&](int x, int y) {
      return x >= 0 && y >= 0 && x < d.w && y < d.h && sel[(size_t)(d.h - 1 - y) * d.w + x] >= 128;
   };
   struct Seg { float ax, ay, bx, by; };
   static std::vector<Seg> segs;
   segs.clear();
   constexpr size_t kMaxSegs = 40000;  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
   for (int y = y0; y <= y1 && segs.size() < kMaxSegs; y++)   // horizontal edges, between rows y-1 and y
      for (int x = x0; x < x1;)
      {
         if (in(x, y - 1) == in(x, y))
         {
            x++;
            continue;
         }
         const int s0 = x;
         while (x < x1 && in(x, y - 1) != in(x, y))
            x++;
         segs.push_back({ (float)s0, (float)y, (float)x, (float)y });
      }
   for (int x = x0; x <= x1 && segs.size() < kMaxSegs; x++)   // vertical edges, between columns x-1 and x
      for (int y = y0; y < y1;)
      {
         if (in(x - 1, y) == in(x, y))
         {
            y++;
            continue;
         }
         const int s0 = y;
         while (y < y1 && in(x - 1, y) != in(x, y))
            y++;
         segs.push_back({ (float)x, (float)s0, (float)x, (float)y });
      }
   if (segs.size() >= kMaxSegs)
      return false;
   const ImU32 white = tok::U32(tok::canvas_ink), black = tok::U32(tok::canvas_shade);
   constexpr float kDash = tok::view2d_dash;
   const float march = std::fmod((float)AnimNow() * tok::motion_rate_ants, kDash * 2.0f);  // ui-audit-ok: count (dash period: two dashes)
   for (const Seg& sg : segs)
   {
      const ImVec2 a = ToScreen(doc, sg.ax, sg.ay), b = ToScreen(doc, sg.bx, sg.by);
      // ui-content-begin: 2D canvas: the selection marching ants
      dl->AddLine(a, b, white, tok::view2d_screen_ants_stroke);
      // ui-content-end
      const float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
      if (len < 0.5f)
         continue;
      const ImVec2 u((b.x - a.x) / len, (b.y - a.y) / len);
      // The dash phase follows the screen position, so runs that meet keep one pattern.
      float t = -std::fmod(a.x + a.y + march, kDash * 2.0f);
      for (; t < len; t += kDash * 2.0f)
      {
         const float t0 = std::max(0.0f, t), t1 = std::min(len, t + kDash);
         if (t1 > t0)
            // ui-content-begin: 2D canvas: the selection marching ants
            dl->AddLine(ImVec2(a.x + u.x * t0, a.y + u.y * t0), ImVec2(a.x + u.x * t1, a.y + u.y * t1), black, tok::view2d_screen_ants_stroke);
            // ui-content-end
      }
   }
   return true;
}

// The box of what a paint layer holds (layer px); any other layer, or one drawn bent, its whole box. False when

// the paint layer was read and holds no pixel.

bool ContentRect(Scene2DNode* doc, const Layer& l, float r[4])
{
   float bw = 1, bh = 1;
   doc->LayerBox(l, bw, bh);
   r[0] = 0, r[1] = 0, r[2] = bw, r[3] = bh;
   if (l.kind != Kind::Paint || l.warpOn || l.is3d || l.cropOn)
      return true;
   struct Entry { int id; std::vector<std::string> tiles; bool has; bool blank; float r[4]; };
   static std::vector<Entry> cache;
   for (const Entry& e : cache)
      if (e.id == l.id && e.tiles == l.tiles)
      {
         if (e.has)
            std::copy(e.r, e.r + 4, r);
         return !e.blank;
      }
   Entry e{ l.id, l.tiles, false, false, { 0, 0, bw, bh } };
   std::vector<uint8_t> px;
   int w = 0, h = 0;
   if (doc->ReadPaint(l.id, px, w, h) && w > 0 && h > 0 && px.size() >= (size_t)w * h * 4)  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
   {
      int x0 = w, y0 = h, x1 = -1, y1 = -1;
      for (int y = 0; y < h; y++)
         for (int x = 0; x < w; x++)
            if (px[((size_t)y * w + x) * 4 + 3] > 8)
            {
               x0 = std::min(x0, x); x1 = std::max(x1, x);
               y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
      if (x1 >= x0)
      {
         // Rows come bottom first; the box runs top down.
         const float kx = bw / (float)w, ky = bh / (float)h;
         e.r[0] = x0 * kx, e.r[2] = (x1 + 1) * kx;
         e.r[1] = (h - 1 - y1) * ky, e.r[3] = (h - y0) * ky;
         e.has = true;
      }
      e.blank = !e.has;
   }
   cache.erase(std::remove_if(cache.begin(), cache.end(), [&](const Entry& c) { return c.id == l.id; }), cache.end());
   if (cache.size() > tok::view2d_content_rect_limit)
      cache.erase(cache.begin());
   cache.push_back(e);
   if (e.has)
      std::copy(e.r, e.r + 4, r);
   return !e.blank;
}

// The content rect's four corners on the document (clockwise from top-left), for the outline and the rotate zone.

void ContentCorners(Scene2DNode* doc, const Layer& l, float c[8])
{
   float r[4], m[6], bw = 1, bh = 1;
   ContentRect(doc, l, r);
   doc->LayerBox(l, bw, bh);
   if (r[0] == 0 && r[1] == 0 && r[2] == bw && r[3] == bh)
   {
      doc->Corners(l, c);
      return;
   }
   doc->LayerMatrix(l, m);
   const float pts[8] = { r[0], r[1], r[2], r[1], r[2], r[3], r[0], r[3] };
   for (int i = 0; i < 4; i++)
      Apply(m, pts[i * 2], pts[i * 2 + 1], c[i * 2], c[i * 2 + 1]);
}

void HandlePoint(Scene2DNode* doc, const Layer& l, float fx, float fy, ImVec2& out)
{
   // A distorted layer: the handles sit on its pulled corners (and between them).
   float c[8];
   if (l.warpOn && doc->Corners(l, c))
   {
      const float tx = c[0] + (c[2] - c[0]) * fx, ty = c[1] + (c[3] - c[1]) * fx;
      const float bx = c[6] + (c[4] - c[6]) * fx, by = c[7] + (c[5] - c[7]) * fx;
      out = ToScreen(doc, tx + (bx - tx) * fy, ty + (by - ty) * fy);
      return;
   }
   float r[4], m[6], x, y;
   ContentRect(doc, l, r);
   doc->LayerMatrix(l, m);
   Apply(m, r[0] + fx * (r[2] - r[0]), r[1] + fy * (r[3] - r[1]), x, y);
   out = ToScreen(doc, x, y);
}

// Which handle (0..7) or the rotate zone (8) of the active layer the pointer is over; -1 none.

int HoverHandle(Scene2DNode* doc, const Layer& l, ImVec2 mouse)
{
   for (int i = 0; i < 8; i++)
   {
      ImVec2 p;
      HandlePoint(doc, l, kHandleAt[i][0], kHandleAt[i][1], p);
      if (std::fabs(mouse.x - p.x) <= kHandle && std::fabs(mouse.y - p.y) <= kHandle)
         return i;
   }
   for (int i = 0; i < 8; i += 2)
   {
      ImVec2 p;
      HandlePoint(doc, l, kHandleAt[i][0], kHandleAt[i][1], p);
      const float dx = mouse.x - p.x, dy = mouse.y - p.y;
      if (dx * dx + dy * dy <= tok::view2d_hover_handle_ratio * 22.0f)
      {
         float c[8];
         ContentCorners(doc, l, c);
         if (!InQuad(c, ToDoc(doc, mouse)))
            return 8;
      }
   }
   return -1;
}

void BeginOp(Scene2DNode* doc, int kind, ImVec2 mouse, const char* undo)
{
   sOp = Op();
   sOp.kind = kind;
   sOp.start = mouse;
   sOp.pan0 = sPan;
   if (FreeTransformOn(doc) && (kind == 1 || kind == 2 || kind == 3 || kind == 20 || kind == 21))
      undo = nullptr;   // the free transform's one step covers it
   if (undo != nullptr)
   {
      sOp.undo0 = gUndoStack.size();
      PushUndoCheckpoint(undo);
   }
   for (int id : MovingIds(doc))
      if (const Layer* l = doc->FindLayer(id))
         sOp.before.push_back(*l);
   if (Layer* a = Active(doc))
      sOp.l0 = *a;
}

// A group or several layers picked: one upright box around them all, scaled (20) and turned (21) as one, like

// Photoshop's Free Transform on a group or a multi-layer selection.

bool GroupTarget(Scene2DNode* doc)
{
   const Layer* a = Active(doc);
   if (sTool != kMove || a == nullptr || (sSel.size() == 1 && a->kind != Kind::Group))
      return false;
   return !MovingIds(doc).empty();
}

// The outermost movable group a layer sits in, or the layer itself.

int OuterGroup(Scene2DNode* doc, int id)
{
   int out = id;
   for (const Layer* up = doc->FindLayer(id); up != nullptr && up->parent != 0;)
   {
      up = doc->FindLayer(up->parent);
      if (up != nullptr && up->kind == Kind::Group && Movable(doc, *up))
         out = up->id;
   }
   return out;
}

ImVec2 GroupHandlePoint(Scene2DNode* doc, const float lo[2], const float hi[2], int i)
{
   return ToScreen(doc, lo[0] + (hi[0] - lo[0]) * kHandleAt[i][0], lo[1] + (hi[1] - lo[1]) * kHandleAt[i][1]);
}

int HoverGroupHandle(Scene2DNode* doc, ImVec2 mouse)
{
   float lo[2], hi[2];
   if (!SelBounds(doc, lo, hi))
      return -1;
   for (int i = 0; i < 8; i++)
   {
      const ImVec2 p = GroupHandlePoint(doc, lo, hi, i);
      if (std::fabs(mouse.x - p.x) <= kHandle && std::fabs(mouse.y - p.y) <= kHandle)
         return i;
   }
   const ImVec2 md = ToDoc(doc, mouse);
   const bool inside = md.x >= lo[0] && md.x <= hi[0] && md.y >= lo[1] && md.y <= hi[1];
   for (int i = 0; i < 8; i += 2)
   {
      const ImVec2 p = GroupHandlePoint(doc, lo, hi, i);
      const float dx = mouse.x - p.x, dy = mouse.y - p.y;
      if (!inside && dx * dx + dy * dy <= tok::view2d_hover_group_handle_ratio * 22.0f)
         return tok::view2d_hover_group;
   }
   return -1;
}

// One layer of the group, put back from its start state: its box centre goes where the group's move takes it,

// its own scale and angle take the rest.

void PlaceInGroup(Scene2DNode* doc, Layer& l, const Layer& b, float kx, float ky, float turnDeg, ImVec2 fix)
{
   float bw = 1, bh = 1, m0[6], px, py;
   doc->LayerBox(b, bw, bh);
   doc->LayerMatrix(b, m0);
   Apply(m0, bw * 0.5f, bh * 0.5f, px, py);
   const float r = turnDeg * kPi / tok::view2d_r_ratio, cs = std::cos(r), sn = std::sin(r);
   const float qx = fix.x + ((px - fix.x) * cs - (py - fix.y) * sn) * kx;
   const float qy = fix.y + ((px - fix.x) * sn + (py - fix.y) * cs) * ky;
   l = b;
   // A layer turned a quarter takes the group's width scale on its height.
   const bool quarter = std::fabs(std::fabs(std::remainder(b.angle, 180.0f)) - 90.0f) < 45.0f;
   l.sx = b.sx * (quarter ? ky : kx);
   l.sy = b.sy * (quarter ? kx : ky);
   l.angle = std::fmod(b.angle + turnDeg + 540.0f, 360.0f) - 180.0f;
   float m1[6], nx, ny;
   doc->LayerMatrix(l, m1);
   Apply(m1, bw * 0.5f, bh * 0.5f, nx, ny);
   l.x += qx - nx;
   l.y += qy - ny;
}

void ScaleGroup(Scene2DNode* doc, ImVec2 mouse)
{
   const float* g = sOp.g0;
   const float w = std::max(g[2] - g[0], tok::view2d_scale_group_min), h = std::max(g[3] - g[1], tok::view2d_scale_group_min);
   const float ox = sOp.fromCentre ? 0.5f : 1.0f - sOp.hx, oy = sOp.fromCentre ? 0.5f : 1.0f - sOp.hy;
   const ImVec2 md = ToDoc(doc, mouse);
   const float bx = (md.x - g[0]) / w, by = (md.y - g[1]) / h;
   float kx = std::fabs(sOp.hx - ox) > 1e-3f ? (bx - ox) / (sOp.hx - ox) : 1.0f;
   float ky = std::fabs(sOp.hy - oy) > 1e-3f ? (by - oy) / (sOp.hy - oy) : 1.0f;
   const bool corner = std::fabs(sOp.hx - 0.5f) > 0.1f && std::fabs(sOp.hy - 0.5f) > 0.1f;
   if (corner && !ImGui::GetIO().KeyShift)
      kx = ky = std::fabs(kx) > std::fabs(ky) ? kx : ky;
   if (!corner && std::fabs(sOp.hx - 0.5f) < 0.1f) kx = 1.0f;
   if (!corner && std::fabs(sOp.hy - 0.5f) < 0.1f) ky = 1.0f;
   kx = std::fabs(kx) < 1e-3f ? 1e-3f : kx;
   ky = std::fabs(ky) < 1e-3f ? 1e-3f : ky;
   const ImVec2 fix(g[0] + ox * w, g[1] + oy * h);
   for (const Layer& b : sOp.before)
      if (Layer* l = doc->FindLayer(b.id))
         PlaceInGroup(doc, *l, b, kx, ky, 0.0f, fix);
   Touch();
}

void RotateGroup(Scene2DNode* doc, ImVec2 mouse)
{
   const float* g = sOp.g0;
   const ImVec2 cd((g[0] + g[2]) * 0.5f, (g[1] + g[3]) * 0.5f), c = ToScreen(doc, cd.x, cd.y);
   const float a0 = std::atan2(sOp.start.y - c.y, sOp.start.x - c.x), a1 = std::atan2(mouse.y - c.y, mouse.x - c.x);
   float turn = (a1 - a0) * 180.0f / kPi;
   if (ImGui::GetIO().KeyShift)
      turn = std::round(turn / 15.0f) * 15.0f;
   for (const Layer& b : sOp.before)
      if (Layer* l = doc->FindLayer(b.id))
         PlaceInGroup(doc, *l, b, 1.0f, 1.0f, turn, cd);
   Touch();
}

// Flip (about the picked layers' middle) and quarter turns, for one layer or many. A mirrored box is the same box

// with its x (or y) scale negated and its angle negated; pulled corners mirror with it.

bool Flippable(const Layer& l) { return l.kind != Kind::Group && l.kind != Kind::Fill && l.kind != Kind::Adjust; }

// Flip and quarter turns pivot on what the selection shows (Photoshop's transform box): a cut-out eye on a

// document-sized layer, or a photo masked down to an eye, turns about the eye, not the whole layer.

// Flip and turn pivot on what the layers hold (their content boxes, groups through their layers), not their

// document-sized boxes: a cut-out eye flips where it is. Unclipped by the canvas, so two flips land back.

bool PivotBounds(Scene2DNode* doc, float lo[2], float hi[2])
{
   // Lifted pixels turn about the marquee's own box (PhotoCraft: the transform frame is the selection bounds).
   if (sFloat.id != 0 && !FreeTransformOn(doc) && doc->SelectionBounds(lo, hi))
      return true;
   if (FreeTransformOn(doc))
      return SelBounds(doc, lo, hi);
   lo[0] = lo[1] = 1e30f;
   hi[0] = hi[1] = -1e30f;
   bool any = false;
   std::vector<int> todo(sSel.begin(), sSel.end());
   while (!todo.empty())
   {
      const int id = todo.back();
      todo.pop_back();
      const Layer* l = doc->FindLayer(id);
      if (l == nullptr)
         continue;
      if (l->kind == Kind::Group)
      {
         for (int k : doc->ChildrenOf(id))
            todo.push_back(k);
         continue;
      }
      if (l->kind == Kind::Fill || l->kind == Kind::Adjust)
         continue;
      float c[8];
      ContentCorners(doc, *l, c);
      for (int k = 0; k < 4; k++)
      {
         lo[0] = std::min(lo[0], c[k * 2]), hi[0] = std::max(hi[0], c[k * 2]);
         lo[1] = std::min(lo[1], c[k * 2 + 1]), hi[1] = std::max(hi[1], c[k * 2 + 1]);
      }
      any = true;
   }
   return any ? true : SelBounds(doc, lo, hi);
}

void FlipSelection(Scene2DNode* doc, bool vertical)
{
   bool lift = !FreeTransformOn(doc) && CanLift(doc);
   if (lift)
   {
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint(vertical ? "Flip vertical" : "Flip horizontal");
      lift = LiftSelection(doc);
      if (!lift)
         RollbackUndoTo(undo0);   // nothing lifted: the whole layer turns, under its own step
   }
   float lo[2], hi[2];
   if (!PivotBounds(doc, lo, hi))
   {
      DropFloat(doc);
      return;
   }
   const float px = (lo[0] + hi[0]) * 0.5f, py = (lo[1] + hi[1]) * 0.5f;
   if (!FreeTransformOn(doc) && !lift)
      PushUndoCheckpoint(vertical ? "Flip vertical" : "Flip horizontal");
   for (int id : MovingIds(doc))
      if (Layer* l = doc->FindLayer(id); l != nullptr && Flippable(*l))
      {
         float bw = 1, bh = 1, m[6], cx, cy;
         doc->LayerBox(*l, bw, bh);
         doc->LayerMatrix(*l, m);
         Apply(m, bw * 0.5f, bh * 0.5f, cx, cy);
         if (vertical)
            l->flipY = !l->flipY;
         else
            l->flipX = !l->flipX;
         l->angle = l->angle == 0.0f ? 0.0f : -l->angle;
         if (l->warpOn)
            for (int k = 0; k < 4; k++)
               l->warp[k * 2 + (vertical ? 1 : 0)] = -l->warp[k * 2 + (vertical ? 1 : 0)];
         float m1[6], nx, ny;
         doc->LayerMatrix(*l, m1);
         Apply(m1, bw * 0.5f, bh * 0.5f, nx, ny);
         l->x += (vertical ? cx : tok::view2d_flip_selection_ratio * px - cx) - nx;
         l->y += (vertical ? tok::view2d_flip_selection_ratio * py - cy : cy) - ny;
      }
   if (lift)
      DropFloat(doc);
   Touch();
}

void TurnSelection(Scene2DNode* doc, float deg)
{
   bool lift = !FreeTransformOn(doc) && CanLift(doc);
   if (lift)
   {
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint("Rotate selection");
      lift = LiftSelection(doc);
      if (!lift)
         RollbackUndoTo(undo0);   // nothing lifted: the whole layer turns, under its own step
   }
   float lo[2], hi[2];
   if (!PivotBounds(doc, lo, hi))
   {
      DropFloat(doc);
      return;
   }
   const ImVec2 pivot((lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f);
   if (!FreeTransformOn(doc) && !lift)
      PushUndoCheckpoint("Rotate layers");
   for (int id : MovingIds(doc))
      if (Layer* l = doc->FindLayer(id); l != nullptr && Flippable(*l))
      {
         const Layer b = *l;
         PlaceInGroup(doc, *l, b, 1.0f, 1.0f, deg, pivot);
         if (b.warpOn)
         {
            // Pulled corners are document offsets: they turn with the layer.
            const float r = deg * kPi / tok::view2d_r_ratio, cs = std::cos(r), sn = std::sin(r);
            for (int k = 0; k < 4; k++)
            {
               const float wx = b.warp[k * 2], wy = b.warp[k * 2 + 1];
               l->warp[k * 2] = wx * cs - wy * sn;
               l->warp[k * 2 + 1] = wx * sn + wy * cs;
            }
         }
      }
   if (lift)
      DropFloat(doc);
   Touch();
}

bool CanWarp(Scene2DNode* doc)
{
   const Layer* l = Active(doc);
   return l != nullptr && l->kind != Kind::Group && l->kind != Kind::Fill && l->kind != Kind::Adjust && !doc->IsObjectLayer(*l);
}

// Distort, perspective and skew all move the layer's corners (warp: document px per corner, TL TR BR BL).

void WarpActive(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   if (l == nullptr || sOp.warpHandle < 0)
      return;
   const Layer& l0 = sOp.l0;
   const ImVec2 md = ToDoc(doc, mouse);
   float dx = md.x - sOp.docStart.x, dy = md.y - sOp.docStart.y;
   *l = l0;
   l->warpOn = true;
   float c[8];
   if (!doc->Corners(l0, c))
      return;
   auto pull = [&](int k, float x, float y) { l->warp[k * 2] += x; l->warp[k * 2 + 1] += y; };
   const int h = sOp.warpHandle;
   if (h % tok::view2d_warp_active_period == 0)
   {
      const int k = h == 0 ? 0 : h == 2 ? 1 : h == 4 ? 2 : 3;   // handle -> corner (TL TR BR BL)
      if (sOp.warpStyle == 1)
      {
         // Skew: the corner slides along whichever of its two edges the drag follows more.
         float best = 0.0f, bx = 0.0f, by = 0.0f;
         for (int o : { k ^ 1, 3 - k })
         {
            float ex = c[o * 2] - c[k * 2], ey = c[o * 2 + 1] - c[k * 2 + 1];
            const float len = std::max(1e-3f, std::sqrt(ex * ex + ey * ey));
            ex /= len;
            ey /= len;
            const float t = dx * ex + dy * ey;
            if (std::fabs(t) > std::fabs(best))
            {
               best = t;
               bx = ex * t;
               by = ey * t;
            }
         }
         pull(k, bx, by);
      }
      else if (!sOp.perspective)
         pull(k, dx, dy);
      else if (std::fabs(dx) >= std::fabs(dy))
      {
         pull(k, dx, 0.0f);   // along the top or bottom edge: its other corner moves the other way
         pull(k ^ 1, -dx, 0.0f);
      }
      else
      {
         pull(k, 0.0f, dy);   // along the left or right edge
         pull(3 - k, 0.0f, -dy);
      }
   }
   else
   {
      // An edge slides along itself: both its corners move by the drag along the edge.
      const int a = h == 1 ? 0 : h == 3 ? 1 : h == 5 ? 2 : 3, b = (a + 1) % 4;  // ui-audit-ok: index (corner handle index)
      if (sOp.warpStyle == 2)
      {
         pull(a, dx, dy);   // distort: the edge goes where it is dragged
         pull(b, dx, dy);
         Touch();
         return;
      }
      float ex = c[b * 2] - c[a * 2], ey = c[b * 2 + 1] - c[a * 2 + 1];
      const float len = std::max(1e-3f, std::sqrt(ex * ex + ey * ey));
      ex /= len;
      ey /= len;
      const float t = dx * ex + dy * ey;
      pull(a, ex * t, ey * t);
      pull(b, ex * t, ey * t);
   }
   Touch();
}

// Mesh warp: a 4 x 4 grid on the active paint layer. A drag moves one point; the pixels are pulled from the layer

// as it was when this warp began, so a second drag does not resample the first.

// The mesh's rest grid fitted to what the layer draws (its ink box plus a margin), so the handles sit on the picture,

// not on the page corners. Kept per layer and tiles, since finding the box reads the layer back.

bool MeshRestFit(Scene2DNode* doc, const Layer& l, Scene2DNode::WarpGrid& out)
{
   static int cId = 0;
   static std::vector<std::string> cTiles;
   static Scene2DNode::WarpGrid cGrid;
   if (l.kind == Kind::Paint && cId == l.id && cTiles == l.tiles)
   {
      out = cGrid;
      return true;
   }
   if (l.kind != Kind::Paint)
      return doc->MeshRest(l.id, out);
   const std::vector<uint8_t>* px = LayerInk(doc, l.id);
   const int w = doc->Doc().w, h = doc->Doc().h;
   int x0 = w, y0 = h, x1 = -1, y1 = -1;
   if (px != nullptr)
      for (int y = 0; y < h; y++)
         for (int x = 0; x < w; x++)
            if ((*px)[((size_t)y * w + x) * 4 + 3] > 8)
            {
               x0 = std::min(x0, x); x1 = std::max(x1, x);
               y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
   if (x1 < x0)
      return doc->MeshRest(l.id, out);
   // On the ink's bounds, as Photoshop's warp grid sits on the layer's bounds.
   const float bx0 = (float)x0, by0 = (float)y0, bx1 = (float)(x1 + 1), by1 = (float)(y1 + 1);
   const float c[8] = { bx0, by0, bx1, by0, bx1, by1, bx0, by1 };
   out = Scene2DNode::WarpGrid();
   Scene2DNode::WarpGridRest(out, c);
   cId = l.id;
   cTiles = l.tiles;
   cGrid = out;
   return true;
}

// A press on a handle of the mesh being pulled keeps that layer; anywhere else the target rule picks again.

bool NearMeshHandle(Scene2DNode* doc, ImVec2 mouse)
{
   const Layer* al = Active(doc);
   if (al == nullptr || sMeshId != al->id)
      return false;
   for (int k = 0; k < sMeshG.Count(); k++)
   {
      const ImVec2 q = ToScreen(doc, sMeshG.pts[k * 2], sMeshG.pts[k * 2 + 1]);
      if (std::hypot(q.x - mouse.x, q.y - mouse.y) < tok::view2d_near_mesh_handle_limit)
         return true;
   }
   return false;
}

void MeshPress(Scene2DNode* doc, ImVec2 mouse)
{
   // A node, text or vector layer is turned into a pixel copy to bend (the original kept, hidden), as the user
   // asked: the image, object or text becomes a mesh you pull.
   if (Layer* a = Active(doc); a != nullptr && !PaintRefused(doc) &&
                               (a->kind == Kind::Text || a->kind == Kind::Vector || (a->kind == Kind::Node && !a->HasSkin())))
   {
      PushUndoCheckpoint("Rasterise a copy");
      RasterCopy(doc, a->id);
   }
   Layer* al = Active(doc);
   if (al == nullptr || PaintRefused(doc))
      return;
   if (sMeshId != al->id || (al->tiles != sMeshFrom && al->tiles != sMeshStored) ||
       (al->mtiles != sMeshMaskFrom && al->mtiles != sMeshMaskStored))
   {
      if (!MeshRestFit(doc, *al, sMeshG))
         return;
      sMeshG0 = sMeshG;
      sMeshId = al->id;
      sMeshFrom = al->tiles;
      sMeshStored = al->tiles;
      sMeshMaskFrom = sMeshMaskStored = al->mtiles;
   }
   sMeshPoint = -1;
   // An armed split lands where the click sits on the grid (Photoshop's Split Warp, then a click).
   if (sMeshSplit >= 0)
   {
      float st[2] = { 0.5f, 0.5f };
      if (Scene2DNode::WarpGridParam(sMeshG, sMouseDoc.x, sMouseDoc.y, st[0], st[1]))
         Scene2DNode::SplitWarpGrid(sMeshG, sMeshG0, st[0], st[1], sMeshSplit);
      sMeshSplit = -1;
      Touch();
      return;
   }
   float bd = 10.0f;
   for (int k = 0; k < sMeshG.Count(); k++)
   {
      const ImVec2 q = ToScreen(doc, sMeshG.pts[k * 2], sMeshG.pts[k * 2 + 1]);
      const float dd = std::hypot(q.x - mouse.x, q.y - mouse.y);
      if (dd < bd) { bd = dd; sMeshPoint = k; }
   }
   if (sMeshPoint < 0)
   {
      // Inside the grid but off a handle: the nearest point follows the drag, so pulling on the picture bends it.
      float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
      for (int k = 0; k < sMeshG.Count(); k++)
      {
         lo[0] = std::min(lo[0], sMeshG.pts[k * 2]); hi[0] = std::max(hi[0], sMeshG.pts[k * 2]);
         lo[1] = std::min(lo[1], sMeshG.pts[k * 2 + 1]); hi[1] = std::max(hi[1], sMeshG.pts[k * 2 + 1]);
      }
      if (sMouseDoc.x < lo[0] || sMouseDoc.y < lo[1] || sMouseDoc.x > hi[0] || sMouseDoc.y > hi[1])
         return;
      float best = 1e30f;
      for (int k = 0; k < sMeshG.Count(); k++)
      {
         const float dd = std::hypot(sMeshG.pts[k * 2] - sMouseDoc.x, sMeshG.pts[k * 2 + 1] - sMouseDoc.y);
         if (dd < best) { best = dd; sMeshPoint = k; }
      }
   }
   sMeshGrab = ImVec2(sMeshG.pts[sMeshPoint * 2] - sMouseDoc.x, sMeshG.pts[sMeshPoint * 2 + 1] - sMouseDoc.y);
   PushUndoCheckpoint("Mesh warp");
   sOp = Op();
   sOp.kind = 27;
   sOp.start = mouse;
   sOp.docStart = sMouseDoc;
}

void MeshDrag(Scene2DNode* doc)
{
   if (sMeshPoint < 0 || sMeshPoint >= sMeshG.Count())
      return;
   sMeshG.pts[sMeshPoint * 2] = sMouseDoc.x + sMeshGrab.x;
   sMeshG.pts[sMeshPoint * 2 + 1] = sMouseDoc.y + sMeshGrab.y;
   if (doc->MeshWarp(sMeshId, sMeshFrom, sMeshG, false, sMeshNearest, &sMeshG0, &sMeshMaskFrom))
      Touch();
}

void MeshRelease(Scene2DNode* doc)
{
   if (sMeshPoint >= 0 && doc->MeshWarp(sMeshId, sMeshFrom, sMeshG, true, sMeshNearest, &sMeshG0, &sMeshMaskFrom))
      if (const Layer* l = doc->FindLayer(sMeshId))
      {
         sMeshStored = l->tiles;
         sMeshMaskStored = l->mtiles;
      }
   sMeshPoint = -1;
   Touch();
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

// What the newer pixel tools show on the canvas: boxes and lines being dragged, the mesh, corners, the spot.

void DrawToolOverlays(Scene2DNode* doc, ImDrawList* dl, ImU32 ink, ImU32 shade)
{
   const ImVec2 mouse = ImGui::GetIO().MousePos;
   auto line = [&](ImVec2 a, ImVec2 b) {
      dl->AddLine(a, b, shade, tok::view2d_tool_overlays_stroke);
      dl->AddLine(a, b, ink, tok::view2d_line_stroke_sm);
   };
   auto dot = [&](ImVec2 p, float r, bool hot) {
      dl->AddCircleFilled(p, r + tok::view2d_tool_overlays_gap, shade);
      dl->AddCircleFilled(p, r, hot ? Hex(kOutline) : ink);
   };
   if (sOp.kind == 24)
   {
      AddDocRect(dl, doc, sOp.docStart.x, sOp.docStart.y, sMouseDoc.x, sMouseDoc.y, shade, 2.5f);
      AddDocRect(dl, doc, sOp.docStart.x, sOp.docStart.y, sMouseDoc.x, sMouseDoc.y, ink, 1.0f);
   }
   if (sOp.kind == 25 && doc->HasSelection())
   {
      float lo[2], hi[2];
      if (doc->SelectionBounds(lo, hi))
      {
         const float dx = sMouseDoc.x - sOp.docStart.x, dy = sMouseDoc.y - sOp.docStart.y;
         AddDocRect(dl, doc, lo[0] + dx, lo[1] + dy, hi[0] + dx, hi[1] + dy, shade, 2.5f);
         AddDocRect(dl, doc, lo[0] + dx, lo[1] + dy, hi[0] + dx, hi[1] + dy, ink, 1.0f);
      }
   }
   if (sCam.doc == doc)
   {
      CamPreviewTick(doc);
      if (sCam.tex != 0)
      {
         const ImVec2 a0 = ToScreen(doc, sCam.r[0], sCam.r[1]), a1 = ToScreen(doc, sCam.r[2], sCam.r[3]);
         dl->AddImage((ImTextureID)(intptr_t)sCam.tex, a0, a1);
         dl->AddRect(a0, a1, shade, 0.0f, 0, tok::view2d_line_stroke_sm + tok::view2d_tool_overlays_gap);
         dl->AddRect(a0, a1, ink, 0.0f, 0, tok::view2d_line_stroke_sm);
      }
   }
   if (doc->AiSelectWaiting())
   {
      const char* t = T("Analysing picture");
      const ImVec2 at(ImGui::GetIO().MousePos.x + tok::space_3_5, ImGui::GetIO().MousePos.y + tok::space_3_5);
      dl->AddText(ImVec2(at.x + 1, at.y + 1), shade, t);
      dl->AddText(at, ink, t);
   }
   if (sTool == kClone && ImGui::GetTime() - sCloneAsk < tok::motion_s_hint)
   {
      const char* t = T("Alt-click to set the source");
      const ImVec2 at(ImGui::GetIO().MousePos.x + tok::space_3_5, ImGui::GetIO().MousePos.y + tok::space_3_5);
      dl->AddText(ImVec2(at.x + 1, at.y + 1), shade, t);
      dl->AddText(at, ink, t);
   }
   if (ImGui::GetTime() - sExportNoteT < tok::motion_s_notice && !sExportNote.empty())
   {
      const ImVec2 at(sViewMn.x + tok::space_3, sViewMn.y + tok::space_3);
      dl->AddText(ImVec2(at.x + 1, at.y + 1), shade, sExportNote.c_str());
      dl->AddText(at, ink, sExportNote.c_str());
   }
   if (ImGui::GetTime() - sGroupPickAsk < tok::motion_s_hint)
   {
      const char* t = T("Pick a layer");
      const ImVec2 at(ImGui::GetIO().MousePos.x + tok::space_3_5, ImGui::GetIO().MousePos.y + tok::space_3_5);
      dl->AddText(ImVec2(at.x + 1, at.y + 1), shade, t);
      dl->AddText(at, ink, t);
   }
   if (sTool == kMeasure && sMeasureOn)
   {
      const ImVec2 a = ToScreen(doc, sMeasureA.x, sMeasureA.y), b = ToScreen(doc, sMeasureB.x, sMeasureB.y);
      line(a, b);
      dot(a, 2.5f, false);
      dot(b, 2.5f, false);
      const float dx = sMeasureB.x - sMeasureA.x, dy = sMeasureB.y - sMeasureA.y;
      char t[64];
      std::snprintf(t, sizeof t, "%s  %s", UiFmt::Px(std::hypot(dx, dy)).c, UiFmt::Rad(std::atan2(-dy, dx)).c);
      const ImVec2 at(b.x + tok::space_2_5, b.y + tok::space_1_5);
      dl->AddText(ImVec2(at.x + 1, at.y + 1), shade, t);
      dl->AddText(at, ink, t);
   }
   if (sTool == kMeshWarp)
      if (const Layer* al = Active(doc))
      {
         Scene2DNode::WarpGrid g;
         const bool live = sMeshId == al->id && (al->tiles == sMeshFrom || al->tiles == sMeshStored);
         if (live)
            g = sMeshG;
         if (live || MeshRestFit(doc, *al, g))
         {
            const int nx = g.Nx(), ny = g.Ny();
            auto P = [&](int i, int j) { return ToScreen(doc, g.pts[(j * nx + i) * 2], g.pts[(j * nx + i) * 2 + 1]); };
            for (int j = 0; j < ny; j++)
               for (int i = 0; i < nx; i++)
               {
                  if (i + 1 < nx)
                     line(P(i, j), P(i + 1, j));
                  if (j + 1 < ny)
                     line(P(i, j), P(i, j + 1));
               }
            for (int k = 0; k < nx * ny; k++)
               dot(P(k % nx, k / nx), 3.5f, live && k == sMeshPoint);
         }
      }
   if (sTool == kPerspective)
      if (const Layer* al = Active(doc))
      {
         float c[8];
         if (CanWarp(doc) && doc->Corners(*al, c))
            for (int k = 0; k < 4; k++)
               dot(ToScreen(doc, c[k * 2], c[k * 2 + 1]), 4.0f, sOp.kind == 18 && sOp.warpHandle == k * 2);
      }
   if (sTool == kBlemish && sMouseIn)
   {
      const float r = std::max(tok::view2d_tool_overlays_min, sBlemishSize * 0.5f * sZoom);
      dl->AddCircle(mouse, r, shade, tok::view2d_tool_overlays_segments, tok::view2d_tool_overlays_stroke);
      dl->AddCircle(mouse, r, ink, tok::view2d_tool_overlays_segments, 1.0f);
   }
}

   // ui-content-end

void ScaleActive(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   if (l == nullptr || l->kind == Kind::Group || l->kind == Kind::Fill || l->kind == Kind::Adjust)
      return;
   const Layer& l0 = sOp.l0;
   // Scaled about the content rect (what the handles frame), not the whole layer box.
   float cr[4], m0[6], inv[6];
   ContentRect(doc, l0, cr);
   const float bx0 = cr[0], by0 = cr[1], bw = cr[2] - cr[0], bh = cr[3] - cr[1];
   doc->LayerMatrix(l0, m0);
   InverseOf(m0, inv);
   const ImVec2 md = ToDoc(doc, mouse);
   float bx, by;
   Apply(inv, md.x, md.y, bx, by);
   const float ox = sOp.fromCentre ? 0.5f : 1.0f - sOp.hx, oy = sOp.fromCentre ? 0.5f : 1.0f - sOp.hy;
   float kx = 1.0f, ky = 1.0f;
   if (std::fabs(sOp.hx - ox) > 1e-3f)
      kx = (bx - bx0 - ox * bw) / ((sOp.hx - ox) * bw);
   if (std::fabs(sOp.hy - oy) > 1e-3f)
      ky = (by - by0 - oy * bh) / ((sOp.hy - oy) * bh);
   const bool corner = std::fabs(sOp.hx - 0.5f) > 0.1f && std::fabs(sOp.hy - 0.5f) > 0.1f;
   // Corners keep the proportions unless Shift is held, like current image editors.
   if (corner && !ImGui::GetIO().KeyShift)
   {
      const float k = std::fabs(kx) > std::fabs(ky) ? kx : ky;
      kx = ky = k;
   }
   if (!corner && std::fabs(sOp.hx - 0.5f) < 0.1f) kx = 1.0f;
   if (!corner && std::fabs(sOp.hy - 0.5f) < 0.1f) ky = 1.0f;
   // The fixed point stays where it was on the document.
   float fx0, fy0;
   Apply(m0, bx0 + ox * bw, by0 + oy * bh, fx0, fy0);
   // Magnetic: the dragged handle's edge snaps to the page, guides and other layers' edges and centres, the same
   // targets a move uses. Upright 2D layers only (a turned box has no edge along the page's axes).
   sSnapX.clear();
   sSnapY.clear();
   const bool snap = doc->Doc().snap != (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper);
   if (snap && !l0.is3d && std::fabs(std::remainder(l0.angle, 360.0f)) < 0.01f)
   {
      float hx0, hy0;
      Apply(m0, bx0 + sOp.hx * bw, by0 + sOp.hy * bh, hx0, hy0);
      const std::vector<int> moving = { l0.id };
      float r[2] = { 1.0f, 1.0f };
      bool got[2] = { false, false };
      for (int ax = 0; ax < 2; ax++)
      {
         const float h = ax == 0 ? sOp.hx : sOp.hy, k = ax == 0 ? kx : ky, f = ax == 0 ? fx0 : fy0, h0 = ax == 0 ? hx0 : hy0;
         if (std::fabs(h - tok::px_align) < tok::view2d_scale_active_limit || std::fabs(h0 - f) < 1e-3f)
            continue;
         const float now = f + (h0 - f) * k;
         const float e[3] = { now, now, now };
         const float off = SnapAxis(doc, ax, e, moving);
         if (off != 0.0f && std::fabs(now - f) > 1e-3f)
         {
            r[ax] = (now + off - f) / (now - f);
            got[ax] = true;
         }
      }
      if (corner && !ImGui::GetIO().KeyShift)
      {
         // Proportions held: one snap drives both; the other axis' lines no longer sit on an edge.
         const int use = got[0] && got[1] ? (std::fabs(r[0] - 1.0f) < std::fabs(r[1] - 1.0f) ? 0 : 1) : (got[0] ? 0 : 1);
         if (got[use])
         {
            r[1 - use] = r[use];
            (use == 0 ? sSnapY : sSnapX).clear();
         }
      }
      kx *= r[0];
      ky *= r[1];
   }
   kx = std::fabs(kx) < 1e-3f ? 1e-3f : kx;
   ky = std::fabs(ky) < 1e-3f ? 1e-3f : ky;
   *l = l0;
   l->sx = l0.sx * kx;
   l->sy = l0.sy * ky;
   float m1[6], fx1, fy1;
   doc->LayerMatrix(*l, m1);
   Apply(m1, bx0 + ox * bw, by0 + oy * bh, fx1, fy1);
   l->x += fx0 - fx1;
   l->y += fy0 - fy1;
   Touch();
}

void RotateActive(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   if (l == nullptr || l->kind == Kind::Group || l->kind == Kind::Fill || l->kind == Kind::Adjust)
      return;
   const ImVec2 c = ToScreen(doc, sOp.l0.x, sOp.l0.y);
   const float a0 = std::atan2(sOp.start.y - c.y, sOp.start.x - c.x), a1 = std::atan2(mouse.y - c.y, mouse.x - c.x);
   float angle = sOp.l0.angle + (a1 - a0) * 180.0f / kPi;
   if (ImGui::GetIO().KeyShift)
      angle = std::round(angle / 15.0f) * 15.0f;
   angle = std::fmod(angle + 540.0f, 360.0f) - 180.0f;
   l->angle = angle;
   Touch();
}

bool GizmoScreen(Scene2DNode* doc, const float p[3], ImVec2& out)
{
   float x, y;
   if (!doc->ProjectPoint(p, x, y))
      return false;
   out = ToScreen(doc, x, y);
   return true;
}

// The three directions the gizmo shows for the mode: world X / Y-up / Z for move, the rotation axes for

// rotate, the card's right / up / normal for scale.

void GizmoAxes(Scene2DNode* doc, const Layer& l, int mode, float ax[3][3])
{
   float rot[3][3], card[2][3];
   doc->CardAxes(l, rot, card);
   if (mode == 1)
      std::memcpy(ax, rot, sizeof(rot));
   else if (mode == 2)
   {
      for (int i = 0; i < 3; i++)
      {
         ax[0][i] = card[0][i];
         ax[1][i] = -card[1][i];
      }
      ax[2][0] = card[0][1] * card[1][2] - card[0][2] * card[1][1];
      ax[2][1] = card[0][2] * card[1][0] - card[0][0] * card[1][2];
      ax[2][2] = card[0][0] * card[1][1] - card[0][1] * card[1][0];
   }
   else
   {
      const float w[3][3] = { { 1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } };
      std::memcpy(ax, w, sizeof(w));
   }
}

// World length of the gizmo's arms: a fixed size on screen whatever the depth.

float GizmoLen(Scene2DNode* doc, const Layer& l)
{
   const float p[3] = { l.x, l.y, l.z };
   float x, y, depth = 1.0f;
   doc->ProjectPoint(p, x, y, &depth);
   return kGizmoPx / std::max(sZoom, 1e-4f) * std::max(depth, 1.0f) / std::max(doc->Camera().zoom, 1.0f);
}

// A point of the gizmo on screen: a short step from its centre along `dir` (unit, world), projected and then

// stretched to the gizmo's screen size. A world-sized gizmo seen zoomed far out reached toward the camera and

// bent into huge arcs; this keeps it kGizmoPx and undistorted at any zoom.

bool GizmoPoint(Scene2DNode* doc, const float at[3], const float dir[3], ImVec2 c, float sizePx, ImVec2& out)
{
   float x, y, depth = 1.0f;
   doc->ProjectPoint(at, x, y, &depth);
   const float eps = std::max(depth, 1.0f) * 0.01f;
   const float p[3] = { at[0] + dir[0] * eps, at[1] + dir[1] * eps, at[2] + dir[2] * eps };
   ImVec2 q;
   if (!GizmoScreen(doc, p, q))
      return false;
   const float epsPx = eps * std::max(doc->Camera().zoom, 1.0f) / std::max(depth, 1.0f) * sZoom;
   const float k = sizePx / std::max(epsPx, 1e-6f);
   out = ImVec2(c.x + (q.x - c.x) * k, c.y + (q.y - c.y) * k);
   return true;
}

float SegDist2D(ImVec2 p, ImVec2 a, ImVec2 b)
{
   const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
   const float t = l2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
   return std::hypot(p.x - a.x - dx * t, p.y - a.y - dy * t);
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

// Draws the gizmo; returns the part under the pointer (0..2 axes, 3 centre) or -1.

int DrawGizmo3D(ImDrawList* dl, Scene2DNode* doc, const Layer& l, ImVec2 mouse, int held)
{
   const float at[3] = { l.x, l.y, l.z };
   ImVec2 c;
   if (!GizmoScreen(doc, at, c))
      return -1;
   const int mode = sGizmoMode;
   float ax[3][3];
   GizmoAxes(doc, l, mode, ax);
   const ImU32 white = tok::U32(tok::canvas_ink);
   auto tone = [&](int id, float alpha) { return held == id || (held < 0 && sGizmoHot == id) ? white : Hex(kGizmoHex[id], alpha); };
   int hot = -1;
   float best = 9.0f;
   if (mode == 1)
   {
      for (int a = 0; a < 3; a++)
      {
         // Two vectors across the ring's plane.
         const float* n = ax[a];
         float u[3] = { -n[1], n[0], 0.0f };
         if (std::fabs(n[2]) > 0.9f)
         {
            u[0] = 0.0f;
            u[1] = -n[2];
            u[2] = n[1];
         }
         const float ul = std::max(1e-6f, std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]));
         for (float& v : u) v /= ul;
         const float v[3] = { n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0] };
         ImVec2 prev;
         bool prevOk = false;
         for (int i = 0; i <= 64; i++)
         {
            const float t = (float)i / 64.0f * 2.0f * kPi;
            float dir[3];
            for (int k = 0; k < 3; k++)
               dir[k] = u[k] * std::cos(t) + v[k] * std::sin(t);
            ImVec2 q;
            const bool ok = GizmoPoint(doc, at, dir, c, kGizmoPx, q);
            if (ok && prevOk)
            {
               dl->AddLine(prev, q, tone(a, tok::view2d_tone_alpha), tok::view2d_gizmo3_d_stroke);
               const float d = SegDist2D(mouse, prev, q);
               if (d < best)
               {
                  best = d;
                  hot = a;
               }
            }
            prev = q;
            prevOk = ok;
         }
      }
      return hot;
   }
   for (int a = 0; a < 3; a++)
   {
      if (mode == 2 && a == 2 && !doc->IsObjectLayer(l))
         continue;   // a card has no thickness to scale
      ImVec2 s;
      if (!GizmoPoint(doc, at, ax[a], c, kGizmoPx, s))
         continue;
      const float dx = s.x - c.x, dy = s.y - c.y, sl = std::hypot(dx, dy);
      if (sl < 10.0f)
      {
         // Pointing at the camera: a dot that drags with the pointer's up and down.
         dl->AddCircleFilled(ImVec2(c.x + tok::space_4, c.y - tok::space_4), tok::view2d_gizmo3_d_r, tone(a, 1.0f));
         const float d = std::hypot(mouse.x - c.x - tok::space_4, mouse.y - c.y + tok::space_4);
         if (d < best)
         {
            best = d;
            hot = a;
         }
         continue;
      }
      const ImVec2 dir(dx / sl, dy / sl), side(-dy / sl, dx / sl);
      const ImU32 col = tone(a, 1.0f);
      dl->AddLine(ImVec2(c.x + dir.x * tok::view2d_gizmo3_d_ratio, c.y + dir.y * tok::view2d_gizmo3_d_ratio), s, col, tok::view2d_gizmo3_d_stroke);
      if (mode == 0)
         dl->AddTriangleFilled(ImVec2(s.x + dir.x * tok::view2d_arrow_x_lg, s.y + dir.y * tok::view2d_arrow_x_lg), ImVec2(s.x + side.x * tok::view2d_arrow_x_md, s.y + side.y * tok::view2d_arrow_x_md),
                               ImVec2(s.x - side.x * tok::view2d_arrow_x_md, s.y - side.y * tok::view2d_arrow_x_md), col);
      else
         dl->AddRectFilled(ImVec2(s.x - tok::space_1_25, s.y - tok::space_1_25), ImVec2(s.x + tok::space_1_25, s.y + tok::space_1_25), col);
      const float d = SegDist2D(mouse, c, ImVec2(s.x + dir.x * tok::view2d_arrow_x_lg, s.y + dir.y * tok::view2d_arrow_x_lg));
      if (d < best && std::hypot(mouse.x - c.x, mouse.y - c.y) > tok::view2d_gizmo3_d_limit)
      {
         best = d;
         hot = a;
      }
   }
   dl->AddCircle(c, tok::view2d_ring_r, held == tok::view2d_ring_limit || (held < 0 && sGizmoHot == 3) ? white : tok::U32(tok::canvas_ink, tok::view2d_ring_alpha), tok::view2d_gizmo3_d_segments, tok::view2d_ring_stroke_lg);
   if (std::hypot(mouse.x - c.x, mouse.y - c.y) <= tok::view2d_gizmo3_d_limit_sm)
      hot = 3;
   return hot;
}

   // ui-content-end

void DragGizmo3D(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   if (l == nullptr)
      return;
   const Layer& l0 = sOp.l0;
   const int a = sOp.gizmoAxis, mode = sGizmoMode;
   const float at[3] = { l0.x, l0.y, l0.z };
   ImVec2 c;
   if (!GizmoScreen(doc, at, c))
      return;
   float ax[3][3];
   GizmoAxes(doc, l0, mode, ax);
   const float len = GizmoLen(doc, l0);
   const float mx = mouse.x - sOp.start.x, my = mouse.y - sOp.start.y;
   const bool snap = ImGui::GetIO().KeyShift;
   *l = l0;
   // The axis on screen: how far the pointer moved along it, in arm lengths.
   auto along = [&](int k, float& t) {
      ImVec2 s;
      if (!GizmoPoint(doc, at, ax[k], c, kGizmoPx, s))
         return false;
      const float dx = s.x - c.x, dy = s.y - c.y, l2 = dx * dx + dy * dy;
      t = l2 >= 100.0f ? (mx * dx + my * dy) / l2 : -my / kGizmoPx;
      return true;
   };
   if (mode == 0)
   {
      if (a == 3)
      {
         float depth = 1.0f, x, y;
         doc->ProjectPoint(at, x, y, &depth);
         const float k = std::max(depth, 1.0f) / std::max(doc->Camera().zoom, 1.0f) / std::max(sZoom, 1e-4f);
         l->x = l0.x + mx * k;
         l->y = l0.y + my * k;
      }
      else
      {
         float t = 0.0f;
         if (!along(a, t))
            return;
         float d = t * len;
         if (snap)
            d = std::round(d / 10.0f) * 10.0f;
         l->x = l0.x + ax[a][0] * d;
         l->y = l0.y + ax[a][1] * d;
         l->z = l0.z + ax[a][2] * d;
      }
   }
   else if (mode == 1)
   {
      const float a0 = std::atan2(sOp.start.y - c.y, sOp.start.x - c.x), a1 = std::atan2(mouse.y - c.y, mouse.x - c.x);
      float deg = (a1 - a0) * 180.0f / kPi;
      // Turning the way the pointer goes round: flip when the axis points away from the camera.
      const Scene2DNode::CompCam cam = doc->Camera();
      const float facing = ax[a][0] * cam.rot[6] + ax[a][1] * cam.rot[7] + ax[a][2] * cam.rot[8];
      if (facing < 0.0f)
         deg = -deg;
      float* v = a == 0 ? &l->rx : a == 1 ? &l->ry : &l->angle;
      float r = (a == 0 ? l0.rx : a == 1 ? l0.ry : l0.angle) + deg;
      if (snap)
         r = std::round(r / tok::view2d_drag_gizmo3_d_ratio) * tok::view2d_drag_gizmo3_d_scale;
      *v = std::fmod(r + tok::view2d_drag_gizmo3_d_span, 360.0f) - tok::view2d_v_span;
   }
   else
   {
      float k = 1.0f;
      if (a == 3)
      {
         const float d0 = std::max(1.0f, std::hypot(sOp.start.x - c.x, sOp.start.y - c.y));
         k = std::hypot(mouse.x - c.x, mouse.y - c.y) / d0;
         l->sx = l0.sx * k;
         l->sy = l0.sy * k;
      }
      else
      {
         float t = 0.0f;
         if (!along(a, t))
            return;
         k = std::max(0.01f, 1.0f + t);
         if (snap)
            k = std::max(0.1f, std::round(k * 10.0f) / 10.0f);
         float* v = a == 0 ? &l->sx : a == 1 ? &l->sy : &l->sz;
         *v = (a == 0 ? l0.sx : a == 1 ? l0.sy : l0.sz) * k;
      }
   }
   Touch();
}

// Marquee drag inside the selection: the outline moves by whole pixels, one undo step, Shift keeps it level.

// g0[0..1] is the offset applied so far; the node keeps what passes the canvas edge.

void DragOutline(Scene2DNode* doc, ImVec2 mouse)
{
   if (!sOp.made && std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) < tok::view2d_canvas_limit_sm)
      return;
   const ImVec2 dd = DocDelta(mouse.x - sOp.start.x, mouse.y - sOp.start.y);
   float dx = std::round(dd.x), dy = std::round(dd.y);
   if (ImGui::GetIO().KeyShift)
      (std::fabs(dx) > std::fabs(dy) ? dy : dx) = 0.0f;
   if (dx == sOp.g0[0] && dy == sOp.g0[1])
      return;
   if (!sOp.made)
   {
      SelStep("Move selection outline");
      sOp.made = true;
   }
   doc->ShiftSelection(dx - sOp.g0[0], dy - sOp.g0[1]);
   sOp.g0[0] = dx;
   sOp.g0[1] = dy;
   Touch();
}

void MoveSelection(Scene2DNode* doc, ImVec2 mouse)
{
   const ImVec2 dd = DocDelta(mouse.x - sOp.start.x, mouse.y - sOp.start.y);
   float dx = dd.x, dy = dd.y;
   if (ImGui::GetIO().KeyShift)
      (std::fabs(dx) > std::fabs(dy) ? dy : dx) = 0.0f;
   for (const Layer& b : sOp.before)
      if (Layer* l = doc->FindLayer(b.id))
      {
         l->x = b.x + dx;
         l->y = b.y + dy;
      }
   sSnapX.clear();
   sSnapY.clear();
   const bool snap = doc->Doc().snap != (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper);
   float lo[2], hi[2];
   if (snap && SelBounds(doc, lo, hi))
   {
      std::vector<int> moving;
      for (const Layer& b : sOp.before)
         moving.push_back(b.id);
      const float ex[3] = { lo[0], (lo[0] + hi[0]) * 0.5f, hi[0] }, ey[3] = { lo[1], (lo[1] + hi[1]) * 0.5f, hi[1] };
      const float sx = SnapAxis(doc, 0, ex, moving), sy = SnapAxis(doc, 1, ey, moving);
      for (const Layer& b : sOp.before)
         if (Layer* l = doc->FindLayer(b.id))
         {
            l->x += sx;
            l->y += sy;
         }
   }
   Touch();
}

// The transparency checker on a turned view: cells of 8 screen px laid in document space, only those in sight.

void DrawCheckerTurned(ImDrawList* dl, Scene2DNode* doc)
{
   const float w = (float)doc->Doc().w, h = (float)doc->Doc().h, s = 8.0f / std::max(sZoom, 1e-4f);
   ImVec2 q[4];
   DocRect(doc, 0, 0, w, h, q);
   // ui-content-begin: 2D canvas: the transparency checker
   dl->AddQuadFilled(q[0], q[1], q[2], q[3], tok::U32(tok::canvas_ink));
   // ui-content-end
   float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
   const ImVec2 corner[4] = { sViewMn, ImVec2(sViewMx.x, sViewMn.y), sViewMx, ImVec2(sViewMn.x, sViewMx.y) };
   for (const ImVec2& c : corner)
   {
      const ImVec2 p = ToDoc(doc, c);
      lo[0] = std::min(lo[0], p.x), lo[1] = std::min(lo[1], p.y), hi[0] = std::max(hi[0], p.x), hi[1] = std::max(hi[1], p.y);
   }
   const int i0 = std::max(0, (int)std::floor(lo[0] / s)), i1 = std::min((int)std::ceil(w / s), (int)std::ceil(hi[0] / s));
   const int j0 = std::max(0, (int)std::floor(lo[1] / s)), j1 = std::min((int)std::ceil(h / s), (int)std::ceil(hi[1] / s));
   if ((long long)(i1 - i0) * (j1 - j0) > 40000)
      return;   // far too small to see: the white is enough
   for (int j = j0; j < j1; j++)
      for (int i = i0 + ((i0 + j) % 2 == 0 ? 1 : 0); i < i1; i += 2)
      {
         DocRect(doc, i * s, j * s, std::min(w, (i + 1) * s), std::min(h, (j + 1) * s), q);
         // ui-content-begin: 2D canvas: the transparency checker
         dl->AddQuadFilled(q[0], q[1], q[2], q[3], tok::U32(tok::canvas_check));
         // ui-content-end
      }
}

void DrawChecker(ImDrawList* dl, ImVec2 a, ImVec2 b)
{
   const float s = 8.0f;
   // ui-content-begin: 2D canvas: the transparency checker
   dl->AddRectFilled(a, b, tok::U32(tok::canvas_ink));
   for (float y = a.y; y < b.y; y += s)
      for (float x = a.x + (((int)((y - a.y) / s)) % 2 == 0 ? s : 0.0f); x < b.x; x += 2.0f * s)
         dl->AddRectFilled(ImVec2(x, y), ImVec2(std::min(b.x, x + s), std::min(b.y, y + s)), tok::U32(tok::canvas_check));
   // ui-content-end
}

float RulerStep()
{
   const float steps[] = { 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };
   for (float s : steps)
      if (s * sZoom >= 60.0f)
         return s;
   return 10000.0f;
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

void DrawRulers(ImDrawList* dl, Scene2DNode* doc, ImVec2 mn, ImVec2 mx)
{
   const ImU32 bg = ImGui::GetColorU32(ImGuiCol_FrameBg), text = ImGui::GetColorU32(ImGuiCol_TextDisabled);
   dl->AddRectFilled(mn, ImVec2(mx.x, mn.y + kRuler), bg);
   dl->AddRectFilled(mn, ImVec2(mn.x + kRuler, mx.y), bg);
   if (ViewTurned())
      return;   // the document's axes no longer run along the rulers
   const float step = RulerStep();
   const ImVec2 o = DocOrigin(doc);
   const float x0 = std::floor(((mn.x + kRuler) - o.x) / sZoom / step) * step;
   for (float v = x0; o.x + v * sZoom < mx.x; v += step * 0.1f)
   {
      const float sx = o.x + v * sZoom;
      const bool major = std::fabs(std::fmod(std::fabs(v) + 0.01f * step, step)) < 0.02f * step;
      if (sx < mn.x + kRuler)
         continue;
      dl->AddLine(ImVec2(sx, mn.y + kRuler - (major ? kRuler * tok::view2d_rulers_ratio : tok::view2d_rulers)), ImVec2(sx, mn.y + kRuler), text);
      if (major)
         dl->AddText(ImVec2(sx + tok::space_0_5, mn.y), text, std::to_string((int)std::lround(v)).c_str());
   }
   const float y0 = std::floor(((mn.y + kRuler) - o.y) / sZoom / step) * step;
   for (float v = y0; o.y + v * sZoom < mx.y; v += step * 0.1f)
   {
      const float sy = o.y + v * sZoom;
      const bool major = std::fabs(std::fmod(std::fabs(v) + 0.01f * step, step)) < 0.02f * step;
      if (sy < mn.y + kRuler)
         continue;
      dl->AddLine(ImVec2(mn.x + kRuler - (major ? kRuler * tok::view2d_rulers_ratio : tok::view2d_rulers), sy), ImVec2(mn.x + kRuler, sy), text);
      if (major)
      {
         const std::string s = std::to_string((int)std::lround(v));
         for (size_t i = 0; i < s.size() && i < 5; i++)
            dl->AddText(ImVec2(mn.x + tok::space_0_5, sy + 1.0f + i * tok::view2d_text_y), text, s.substr(i, 1).c_str());
      }
   }
   // Where the pointer is.
   if (sMouseIn)
   {
      const ImVec2 p = ToScreen(doc, sMouseDoc.x, sMouseDoc.y);
      dl->AddLine(ImVec2(p.x, mn.y), ImVec2(p.x, mn.y + kRuler), Hex(kOutline));
      dl->AddLine(ImVec2(mn.x, p.y), ImVec2(mn.x + kRuler, p.y), Hex(kOutline));
   }
}

   // ui-content-end

int HoverGuide(Scene2DNode* doc, ImVec2 mouse, int& axis)
{
   const Scene2DNode::Document& d = doc->Doc();
   if (!d.guidesOn || d.guidesLocked || !sExtras)
      return -1;
   const ImVec2 md = ToDoc(doc, mouse);
   for (int i = 0; i < (int)d.guidesX.size(); i++)
      if (std::fabs(d.guidesX[i] - md.x) * sZoom <= 3.0f)
      {
         axis = 0;
         return i;
      }
   for (int i = 0; i < (int)d.guidesY.size(); i++)
      if (std::fabs(d.guidesY[i] - md.y) * sZoom <= 3.0f)
      {
         axis = 1;
         return i;
      }
   return -1;
}

// From centre: the press is the middle, so the box starts as far the other way.

ImVec2 MarqueeStart(ImVec2 a, ImVec2 e)
{
   if (!sMarqueeCentre)
      return a;
   return ImVec2(tok::view2d_marquee_start_ratio * a.x - e.x, tok::view2d_marquee_start_ratio * a.y - e.y);
}

ImVec2 MarqueeEnd(ImVec2 a, ImVec2 b)
{
   static const float kR[4] = { 0.0f, 1.0f, 4.0f / 3.0f, 16.0f / 9.0f };
   const float sx = b.x >= a.x ? 1.0f : -1.0f, sy = b.y >= a.y ? 1.0f : -1.0f;
   if (sMarqueeRatio == 4)
      return ImVec2(a.x + sx * sMarqueeFixed[0], a.y + sy * sMarqueeFixed[1]);
   if (sMarqueeRatio >= 1 && sMarqueeRatio <= 3)
      return ImVec2(b.x, a.y + sy * std::fabs(b.x - a.x) / kR[sMarqueeRatio]);
   return b;
}

// Width over height for the crop's Ratio, 0 when free.

float CropRatio(Scene2DNode* doc)
{
   static const float kR[7] = { 0.0f, 0.0f, 1.0f, 4.0f / 3.0f, 3.0f / 2.0f, 16.0f / 9.0f, 9.0f / 16.0f };
   if (sCropRatio == 1)
      return doc->Doc().h > 0 ? (float)doc->Doc().w / (float)doc->Doc().h : 0.0f;
   return kR[std::clamp(sCropRatio, 0, 6)];
}

// The crop box set to the ratio, the same centre, as large as fits in the box it was.

void FitCropRatio(Scene2DNode* doc)
{
   const float r = CropRatio(doc);
   if (r <= 0.0f)
      return;
   const float x0 = std::min(sCrop[0], sCrop[2]), x1 = std::max(sCrop[0], sCrop[2]);
   const float y0 = std::min(sCrop[1], sCrop[3]), y1 = std::max(sCrop[1], sCrop[3]);
   float w = x1 - x0, h = y1 - y0;
   if (w / std::max(h, 1.0f) > r)
      w = h * r;
   else
      h = w / r;
   const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
   sCrop[0] = std::round(cx - w * 0.5f);
   sCrop[1] = std::round(cy - h * 0.5f);
   sCrop[2] = std::round(cx + w * 0.5f);
   sCrop[3] = std::round(cy + h * 0.5f);
}

// The crop box's turn: a document point of the unturned box to where it shows, and back.

ImVec2 CropTurn(float x, float y, float deg)
{
   const float cx = (sCrop[0] + sCrop[2]) * 0.5f, cy = (sCrop[1] + sCrop[3]) * 0.5f;
   const float r = deg * kPi / tok::view2d_r_ratio, cs = std::cos(r), sn = std::sin(r);
   return ImVec2(cx + (x - cx) * cs - (y - cy) * sn, cy + (x - cx) * sn + (y - cy) * cs);
}

ImVec2 CropScreen(Scene2DNode* doc, float x, float y)
{
   const ImVec2 q = CropTurn(x, y, sCropAngle);
   return ToScreen(doc, q.x, q.y);
}

bool ApplyCrop(Scene2DNode* doc)
{
   if (sCropPersp)
   {
      const bool ok = doc->PerspectiveCrop(CropQuadF());
      sCropNote = ok ? "" : "A layer reaches past the horizon, or is a 3D card";
      if (ok)
         sCropPersp = false;
      return ok;
   }
   const float x0 = std::min(sCrop[0], sCrop[2]), x1 = std::max(sCrop[0], sCrop[2]);
   const float y0 = std::min(sCrop[1], sCrop[3]), y1 = std::max(sCrop[1], sCrop[3]);
   if (sCropFill && !sSel.empty())
      doc->CropContentAware(sSel.back(), x0, y0, x1, y1, std::fabs(sCropAngle) < 1e-3f ? 0.0f : sCropAngle, sCropDelete);
   else if (std::fabs(sCropAngle) < 1e-3f)
      doc->CropTo(x0, y0, x1, y1, sCropDelete);
   else
      doc->CropRotated((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, x1 - x0, y1 - y0, sCropAngle, sCropDelete);
   // The target size and resolution resample the cropped picture in the same step.
   if (sCropTarget[0] >= 1.0f || sCropTarget[1] >= 1.0f || sCropTarget[2] >= 1.0f)
      doc->ImageSizeDpi((int)std::lround(sCropTarget[0]), (int)std::lround(sCropTarget[1]), sCropTarget[2], false);
   sCropAngle = 0.0f;
   sCropStraighten = false;
   return true;
}

// Perspective on: the quad starts as the box, turned as it shows.

void StartCropQuad()
{
   const float x0 = std::min(sCrop[0], sCrop[2]), x1 = std::max(sCrop[0], sCrop[2]);
   const float y0 = std::min(sCrop[1], sCrop[3]), y1 = std::max(sCrop[1], sCrop[3]);
   const ImVec2 c[4] = { ImVec2(x0, y0), ImVec2(x1, y0), ImVec2(x1, y1), ImVec2(x0, y1) };
   for (int i = 0; i < (int)std::size(c); i++)
   {
      const ImVec2 p = CropTurn(c[i].x, c[i].y, sCropAngle);
      sCropQuad[i] = ImVec2(std::round(p.x), std::round(p.y));
   }
   sCropAngle = 0.0f;
   sCropStraighten = false;
}

// A point of the quad at box fractions (s, t), bilinear.

ImVec2 QuadAt(float s, float t)
{
   const ImVec2* q = sCropQuad;
   const ImVec2 top(q[0].x + (q[1].x - q[0].x) * s, q[0].y + (q[1].y - q[0].y) * s);
   const ImVec2 bot(q[3].x + (q[2].x - q[3].x) * s, q[3].y + (q[2].y - q[3].y) * s);
   return ImVec2(top.x + (bot.x - top.x) * t, top.y + (bot.y - top.y) * t);
}

bool InsideQuad(ImVec2 p)
{
   int sign = 0;
   const int n = (int)std::size(sCropQuad);
   for (int i = 0; i < n; i++)
   {
      const ImVec2 a = sCropQuad[i], b = sCropQuad[(i + 1) % n];
      const float c = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
      const int sg = c > 0 ? 1 : (c < 0 ? -1 : 0);
      if (sg != 0 && sign != 0 && sg != sign)
         return false;
      if (sg != 0)
         sign = sg;
   }
   return true;
}

// Straighten: the drawn line becomes level (or upright, when it is nearer upright), and the box turns with it.

float StraightenAngle(float ax, float ay, float bx, float by)
{
   float deg = std::atan2(by - ay, bx - ax) * tok::view2d_r_ratio / kPi;
   deg = std::remainder(deg, 90.0f);   // -45 .. 45: level or upright, whichever is nearer
   return deg;
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

void DrawCropOverlay(ImDrawList* dl, Scene2DNode* doc)
{
   // Document-space box (or Perspective quad), so it turns with the view; the dim is four bands around it.
   const float x0 = std::min(sCrop[0], sCrop[2]), x1 = std::max(sCrop[0], sCrop[2]);
   const float y0 = std::min(sCrop[1], sCrop[3]), y1 = std::max(sCrop[1], sCrop[3]);
   // A box fraction (s, t) to the screen: the turned box, or the quad.
   auto at = [&](float s, float t) {
      if (sCropPersp)
      {
         const ImVec2 q = QuadAt(s, t);
         return ToScreen(doc, q.x, q.y);
      }
      return CropScreen(doc, x0 + (x1 - x0) * s, y0 + (y1 - y0) * t);
   };
   // Darken dims what falls outside; Reveal off hides it.
   const ImU32 dim = !sCropReveal ? Hex(kPasteboard) : tok::U32(tok::view2d_dim_shade, sCropDarken ? tok::view2d_crop_overlay_dim_2_alpha : 0);
   const ImVec2 box[4] = { at(0, 0), at(1, 0), at(1, 1), at(0, 1) };
   const int n = (int)std::size(box);
   ImVec2 bands[4][4];
   const float far = 1e6f;
   if (sCropPersp)
   {
      // Each edge pushed far out from the quad's centre.
      ImVec2 c(0, 0);
      for (const ImVec2& p : box)
         c = ImVec2(c.x + p.x / n, c.y + p.y / n);
      auto out = [&](ImVec2 p) {
         const float d = std::max(std::hypot(p.x - c.x, p.y - c.y), tok::stroke_scale_1);
         return ImVec2(p.x + (p.x - c.x) / d * far, p.y + (p.y - c.y) / d * far);
      };
      for (int i = 0; i < n; i++)
      {
         const ImVec2 a = box[i], b = box[(i + 1) % n];
         bands[i][0] = a;
         bands[i][1] = b;
         bands[i][2] = out(b);
         bands[i][3] = out(a);
      }
   }
   else
   {
      const float band[4][4] = { { -far, -far, far, y0 }, { -far, y1, far, far }, { -far, y0, x0, y1 }, { x1, y0, far, y1 } };
      // The bands and the box turn with the box (Straighten).
      for (int i = 0; i < n; i++)
      {
         const float* b = band[i];
         bands[i][0] = CropScreen(doc, b[0], b[1]);
         bands[i][1] = CropScreen(doc, b[2], b[1]);
         bands[i][2] = CropScreen(doc, b[2], b[3]);
         bands[i][3] = CropScreen(doc, b[0], b[3]);
      }
   }
   for (const auto& b : bands)
      dl->AddQuadFilled(b[0], b[1], b[2], b[3], dim);
   const ImU32 edge = tok::U32(tok::canvas_ink, tok::view2d_doc_rect_alpha);
   dl->AddPolyline(box, n, edge, ImDrawFlags_Closed, tok::stroke_scale_1);
   for (int i = 1; i < 3 && sCropThirds; i++)
   {
      const float f = i / tok::view2d_x_ratio, g = i / tok::view2d_y_ratio;
      dl->AddLine(at(f, 0), at(f, 1), tok::U32(tok::canvas_ink, tok::view2d_line_alpha_sm));
      dl->AddLine(at(0, g), at(1, g), tok::U32(tok::canvas_ink, tok::view2d_line_alpha_sm));
   }
   // The Straighten line being drawn.
   if (sOp.kind == 5 && sOp.cropHandle == kCropStraightenDrag)
      dl->AddLine(ToScreen(doc, sOp.docStart.x, sOp.docStart.y), ToScreen(doc, sMouseDoc.x, sMouseDoc.y), tok::U32(tok::canvas_ink), tok::stroke_scale_1);
   // Handles: the box's eight, or the quad's four corners.
   const int handles = sCropPersp ? n : (int)std::size(kHandleAt);
   for (int i = 0; i < handles; i++)
   {
      const ImVec2 p = sCropPersp ? box[i] : at(kHandleAt[i][0], kHandleAt[i][1]);
      dl->AddRectFilled(ImVec2(p.x - tok::space_1, p.y - tok::space_1), ImVec2(p.x + tok::space_1, p.y + tok::space_1), tok::U32(tok::canvas_ink));
   }
}

   // ui-content-end

int HoverCropHandle(Scene2DNode* doc, ImVec2 mouse)
{
   if (sCropPersp)
   {
      for (int i = 0; i < (int)std::size(sCropQuad); i++)
      {
         const ImVec2 p = ToScreen(doc, sCropQuad[i].x, sCropQuad[i].y);
         if (std::fabs(mouse.x - p.x) <= kHandle && std::fabs(mouse.y - p.y) <= kHandle)
            return i;
      }
      return InsideQuad(ToDoc(doc, mouse)) ? tok::view2d_hover_crop : -1;
   }
   const float x0 = std::min(sCrop[0], sCrop[2]), x1 = std::max(sCrop[0], sCrop[2]);
   const float y0 = std::min(sCrop[1], sCrop[3]), y1 = std::max(sCrop[1], sCrop[3]);
   for (int i = 0; i < 8; i++)
   {
      const ImVec2 p = CropScreen(doc, x0 + (x1 - x0) * kHandleAt[i][0], y0 + (y1 - y0) * kHandleAt[i][1]);
      if (std::fabs(mouse.x - p.x) <= kHandle && std::fabs(mouse.y - p.y) <= kHandle)
         return i;
   }
   const ImVec2 m0 = ToDoc(doc, mouse), md = CropTurn(m0.x, m0.y, -sCropAngle);
   return md.x > x0 && md.x < x1 && md.y > y0 && md.y < y1 ? tok::view2d_hover_crop : -1;
}

void DragCrop(Scene2DNode* doc, ImVec2 mouse)
{
   if (sOp.cropHandle == kCropStraightenDrag)
      return;   // the line is drawn from the press to the mouse; it lands on release
   if (sCropPersp)
   {
      // A corner goes where the mouse goes; inside, the whole quad moves.
      const ImVec2 dq = DocDelta(mouse.x - sOp.start.x, mouse.y - sOp.start.y);
      std::copy(std::begin(sOp.quadWas), std::end(sOp.quadWas), sCropQuad);
      for (int i = 0; i < (int)std::size(sCropQuad); i++)
         if (sOp.cropHandle == tok::view2d_hover_crop || sOp.cropHandle == i)
            sCropQuad[i] = ImVec2(std::round(sCropQuad[i].x + dq.x), std::round(sCropQuad[i].y + dq.y));
      return;
   }
   // The drag in the turned box's own frame.
   const ImVec2 d0 = DocDelta(mouse.x - sOp.start.x, mouse.y - sOp.start.y);
   const float r = -sCropAngle * kPi / tok::view2d_r_ratio;
   const float dx = d0.x * std::cos(r) - d0.y * std::sin(r), dy = d0.x * std::sin(r) + d0.y * std::cos(r);
   float c[4];
   std::copy(sOp.crop0, sOp.crop0 + 4, c);
   // Normalise so 0,1 is the low corner.
   if (c[0] > c[2]) std::swap(c[0], c[2]);
   if (c[1] > c[3]) std::swap(c[1], c[3]);
   const int h = sOp.cropHandle;
   if (h == 8)
   {
      c[0] += dx; c[2] += dx; c[1] += dy; c[3] += dy;
   }
   else
   {
      const float fx = kHandleAt[h][0], fy = kHandleAt[h][1];
      if (fx == 0) c[0] += dx;
      if (fx == 1) c[2] += dx;
      if (fy == 0) c[1] += dy;
      if (fy == 1) c[3] += dy;
      // A set ratio: a corner keeps the width and moves the free edge; a side handle grows the other side about the centre.
      const float r = CropRatio(doc);
      if (r > 0.0f)
      {
         const float w = std::fabs(c[2] - c[0]), hgt = std::fabs(c[3] - c[1]);
         if (fx != 0.5f && fy != 0.5f)
         {
            const float sgn = (fy == 1 ? c[3] - c[1] : c[1] - c[3]) >= 0.0f || hgt < 1.0f ? 1.0f : -1.0f;
            if (fy == 1) c[3] = c[1] + sgn * w / r;
            else c[1] = c[3] - sgn * w / r;
         }
         else if (fy == 0.5f)
         {
            const float cy = (c[1] + c[3]) * 0.5f;
            c[1] = cy - w / r * 0.5f;
            c[3] = cy + w / r * 0.5f;
         }
         else
         {
            const float cx = (c[0] + c[2]) * 0.5f;
            c[0] = cx - hgt * r * 0.5f;
            c[2] = cx + hgt * r * 0.5f;
         }
      }
   }
   for (float& v : c)
      v = std::round(v);
   std::copy(c, c + 4, sCrop);
}
} // namespace app::v2d
