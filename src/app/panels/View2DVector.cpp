// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
std::string CustomShapeFile() { return AppPaths::AppSupportDir() + "/2dview-custom-shapes.txt"; }

std::vector<CustomShape>& CustomShapes()
{
   if (sCustomLoaded)
      return sCustomShapes;
   sCustomLoaded = true;
   if (std::getenv("INFINITE_VIEW2DTEST") != nullptr)
      return sCustomShapes;   // the self-test keeps the user's shapes untouched
   std::ifstream in(AppPaths::FsPath(CustomShapeFile()));
   std::string line;
   while (std::getline(in, line))
   {
      std::istringstream ls(line);
      std::string field;
      ls >> field;
      if (field == "shape")
      {
         CustomShape c;
         int closed = 1;
         ls >> closed;
         std::getline(ls >> std::ws, c.name);
         c.closed = closed != 0;
         sCustomShapes.push_back(c);
      }
      else if (field == "pts" && !sCustomShapes.empty())
         for (float v; ls >> v;)
            sCustomShapes.back().pts.push_back(v);
   }
   sCustomShapes.erase(std::remove_if(sCustomShapes.begin(), sCustomShapes.end(), [](const CustomShape& c)
                                      { return c.pts.size() < (size_t)(params::view2d::kShapeMinAnchors * params::view2d::kShapeAnchorFloats) || c.pts.size() % params::view2d::kShapeAnchorFloats != 0; }),
                       sCustomShapes.end());
   return sCustomShapes;
}

void SaveCustomShapes()
{
   if (std::getenv("INFINITE_VIEW2DTEST") != nullptr)
      return;
   std::error_code ec;
   std::filesystem::create_directories(AppPaths::AppSupportDir(), ec);
   std::ofstream out(AppPaths::FsPath(CustomShapeFile()));
   for (const CustomShape& c : sCustomShapes)
   {
      out << "shape " << (c.closed ? 1 : 0) << " " << c.name << "\npts";
      for (float v : c.pts)
         out << " " << v;
      out << "\n";
   }
}

// A path item into the library, fitted to its box (anchors and handles); its index, -1 when it is no path.

int DefineCustomShape(const Scene2DNode::Shape& s)
{
   if (s.type != Scene2DNode::Shape::kPath || s.Anchors() < 2)
      return -1;
   float lo[2] = { FLT_MAX, FLT_MAX }, hi[2] = { -FLT_MAX, -FLT_MAX };
   for (size_t i = 0; i < s.pts.size(); i++)
   {
      lo[i % 2] = std::min(lo[i % 2], s.pts[i]);
      hi[i % 2] = std::max(hi[i % 2], s.pts[i]);
   }
   const float w = std::max(hi[0] - lo[0], params::view2d::kShapeMinSpan), h = std::max(hi[1] - lo[1], params::view2d::kShapeMinSpan);
   CustomShape c;
   c.closed = s.closed;
   for (size_t i = 0; i < s.pts.size(); i++)
      c.pts.push_back((s.pts[i] - lo[i % 2]) / (i % 2 == 0 ? w : h));
   std::vector<CustomShape>& lib = CustomShapes();
   c.name = std::string(T("Shape")) + " " + std::to_string(lib.size() + 1);
   lib.push_back(std::move(c));
   SaveCustomShapes();
   return (int)lib.size() - 1;
}

// A custom shape drawn into the box (x0, y0) .. (x1, y1).

void FitCustomShape(const CustomShape& c, Scene2DNode::Shape& s)
{
   s.pts.resize(c.pts.size());
   for (size_t i = 0; i < c.pts.size(); i++)
      s.pts[i] = i % 2 == 0 ? s.x0 + c.pts[i] * (s.x1 - s.x0) : s.y0 + c.pts[i] * (s.y1 - s.y0);
}

int CustomKind() { const int i = sShapeKind - kShapeKinds; return i >= 0 && i < (int)CustomShapes().size() ? i : -1; }

bool VectorTool(int t) { return t == kPen || t == kNode || t == kShape; }

std::vector<Shape>* Items(Layer* l)
{
   if (l == nullptr)
      return nullptr;
   if (sVecTarget == 1 && l->hasVMask)
      return &l->vmask;
   return l->kind == Kind::Vector ? &l->shapes : nullptr;
}

Shape* PickedItem(Scene2DNode* doc)
{
   Layer* a = Active(doc);
   std::vector<Shape>* items = Items(a);
   if (items == nullptr || a->id != sItemLayer || sItem < 0 || sItem >= (int)items->size())
      return nullptr;
   return &(*items)[sItem];
}

// Path mode: the item just drawn leaves its layer (and the layer, when that leaves it empty) and joins the Work

// Path in document px, inside the drag's one history step (named by the tool, "Triangle Tool").

bool ShapeItemToWorkPath(Scene2DNode* doc)
{
   Layer* l = doc->FindLayer(sItemLayer);
   std::vector<Shape>* items = Items(l);
   if (items == nullptr || sItem < 0 || sItem >= (int)items->size())
      return false;
   Shape s = (*items)[(size_t)sItem];
   items->erase(items->begin() + sItem);
   const bool empty = items->empty() && l->kind == Kind::Vector;
   float m[6];
   doc->LayerMatrix(*l, m);
   if (empty)
   {
      doc->RemoveLayer(l->id);
      sSel.clear();
   }
   sItem = -1;
   doc->Commit();
   if (!Scene2DNode::ShapeToPath(s) || !Scene2DNode::TransformShape(s, m))
      return false;
   s.op = Shape::kAdd;
   std::vector<Shape> subs;
   if (const Scene2DNode::DocPath* wp = doc->FindPath(Scene2DNode::kWorkPath))
      subs = wp->subs;
   subs.push_back(s);
   const bool ok = doc->SetWorkPath(std::move(subs));
   fprintf(stderr, "PROBE shape path mode: %s, work path %zu subpaths\n", ok ? "added" : "refused",
           doc->FindPath(Scene2DNode::kWorkPath) != nullptr ? doc->FindPath(Scene2DNode::kWorkPath)->subs.size() : (size_t)0);
   Touch();
   return ok;
}

// Where drawing goes: the active vector layer (or the mask being drawn), else a new vector layer over it.

Layer* DrawTarget(Scene2DNode* doc)
{
   Layer* a = Active(doc);
   if (Items(a) != nullptr)
      return a;
   const int id = PlaceNew(doc, doc->AddVectorLayer(NewAbove(doc))).id;
   SelectOnly(id);
   sVecTarget = 0;
   sItem = -1;
   return doc->FindLayer(id);
}

ImVec2 BoxPt(Scene2DNode* doc, const Layer& l, ImVec2 p)
{
   float bx = 0, by = 0;
   doc->DocToBox(l, p.x, p.y, bx, by);
   return ImVec2(bx, by);
}

ImVec2 BoxScreen(Scene2DNode* doc, const Layer& l, float bx, float by)
{
   float x = 0, y = 0;
   doc->BoxToDoc(l, bx, by, x, y);
   return ToScreen(doc, x, y);
}

bool VectorBounds(const Layer& l, float lo[2], float hi[2])
{
   lo[0] = lo[1] = 1e30f;
   hi[0] = hi[1] = -1e30f;
   for (const Shape& s : l.shapes)
   {
      float a[2], b[2];
      if (!Scene2DNode::ShapeBounds(s, a, b))
         continue;
      lo[0] = std::min(lo[0], a[0]);
      lo[1] = std::min(lo[1], a[1]);
      hi[0] = std::max(hi[0], b[0]);
      hi[1] = std::max(hi[1], b[1]);
   }
   return lo[0] <= hi[0];
}

// A new foreground colour (picker, swatch, eyedropper) carries into the next shape fill and the next text,

// as in Photoshop and Affinity. A colour set on the shape or text bar itself holds until the foreground moves again.

void TakeForeground()
{
   static float seen[3] = { 0.0f, 0.0f, 0.0f };
   if (seen[0] == sFg[0] && seen[1] == sFg[1] && seen[2] == sFg[2])
      return;
   std::copy(sFg, sFg + 3, seen);
   std::copy(sFg, sFg + 3, sStyle.fillC);
   sStyle.fillC[3] = 1.0f;
   if (sStyle.fillType == 0)
      sStyle.fillOn = true;
   std::copy(sFg, sFg + 3, sTextC);
   sTextC[3] = 1.0f;
}

void CopyStyle(const Shape& from, Shape& to)
{
   to.fillOn = from.fillOn;
   to.strokeOn = from.strokeOn;
   std::copy(from.fillC, from.fillC + 4, to.fillC);
   to.fillType = from.fillType;
   to.fillAngle = from.fillAngle;
   to.fillStops = from.fillStops;
   std::copy(from.strokeC, from.strokeC + 4, to.strokeC);
   to.width = from.width;
   to.cap = from.cap;
   to.join = from.join;
   to.align = from.align;
   to.dash = from.dash;
   to.gap = from.gap;
   to.op = from.op;
}

// Shape tool: the item appears once the drag has moved, so a stray click leaves nothing behind.

void DragShape(Scene2DNode* doc, ImVec2 mouse)
{
   const ImGuiIO& io = ImGui::GetIO();
   if (!sOp.made)
   {
      if (std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) < tok::view2d_drag_shape_limit)
         return;
      PushUndoCheckpoint(ShapeDrawName(sShapeKind, true));
      Layer* l = DrawTarget(doc);
      std::vector<Shape>* items = Items(l);
      if (items == nullptr)
         return;
      static const int kTypes[kShapeKinds] = { Shape::kRect, Shape::kRect, Shape::kEllipse, Shape::kPolygon, Shape::kStar, Shape::kLine,
                                               Shape::kTriangle };
      TakeForeground();
      Shape s = sStyle;
      s.type = CustomKind() >= 0 ? Shape::kPath : kTypes[std::clamp(sShapeKind, 0, kShapeKinds - 1)];
      // Rounded always rounds; polygon, star and triangle take the bar's Radius; the rest have none.
      s.radius = sShapeKind == 1 ? std::max(1.0f, sStyle.radius) : s.type == Shape::kPolygon || s.type == Shape::kStar || s.type == Shape::kTriangle
                                                                    ? sStyle.radius : 0.0f;
      s.pts.clear();
      s.svg.clear();
      s.closed = CustomKind() >= 0 && CustomShapes()[(size_t)CustomKind()].closed;
      if (CustomKind() >= 0)
         s.radius = 0.0f;
      items->push_back(s);
      sItem = (int)items->size() - 1;
      sItemLayer = l->id;
      sOp.made = true;
   }
   Layer* l = Active(doc);
   Shape* s = PickedItem(doc);
   if (l == nullptr || s == nullptr)
      return;
   const ImVec2 a = BoxPt(doc, *l, sOp.docStart), b = BoxPt(doc, *l, sMouseDoc);
   float dx = b.x - a.x, dy = b.y - a.y;
   if (io.KeyShift)
   {
      if (s->type == Shape::kLine)
      {
         const float ang = std::round(std::atan2(dy, dx) / (kPi * 0.25f)) * (kPi * 0.25f), len = std::hypot(dx, dy);
         dx = std::cos(ang) * len;
         dy = std::sin(ang) * len;
      }
      else
      {
         const float m = std::max(std::fabs(dx), std::fabs(dy));
         dx = dx < 0 ? -m : m;
         dy = dy < 0 ? -m : m;
      }
   }
   const bool centre = io.KeyAlt && s->type != Shape::kLine;
   s->x0 = centre ? a.x - dx : a.x;
   s->y0 = centre ? a.y - dy : a.y;
   s->x1 = a.x + dx;
   s->y1 = a.y + dy;
   if (CustomKind() >= 0 && s->type == Shape::kPath)
      FitCustomShape(CustomShapes()[(size_t)CustomKind()], *s);
   Touch();
}

void FinishPen(Scene2DNode* doc)
{
   Layer* a = Active(doc);
   std::vector<Shape>* items = Items(a);
   if (items != nullptr && a->id == sItemLayer && sPenItem >= 0 && sPenItem < (int)items->size() && (*items)[sPenItem].Anchors() < 2)
   {
      items->erase(items->begin() + sPenItem);
      sItem = -1;
      Touch();
   }
   sPenItem = -1;
}

// Pen: a click adds a corner, a drag pulls out smooth handles, a click on the first anchor closes the path.

void PenClick(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   std::vector<Shape>* items = Items(l);
   Shape* open = nullptr;
   if (items != nullptr && l->id == sItemLayer && sPenItem >= 0 && sPenItem < (int)items->size() &&
       (*items)[sPenItem].type == Shape::kPath && !(*items)[sPenItem].closed)
      open = &(*items)[sPenItem];
   if (open == nullptr)
   {
      PushUndoCheckpoint("Pen path");
      l = DrawTarget(doc);
      items = Items(l);
      if (items == nullptr)
         return;
      TakeForeground();
      Shape s = sStyle;
      s.type = Shape::kPath;
      s.pts.clear();
      s.svg.clear();
      s.closed = false;
      items->push_back(s);
      sPenItem = sItem = (int)items->size() - 1;
      sItemLayer = l->id;
      open = &items->back();
   }
   else
      PushUndoCheckpoint("Pen point");
   sOp = Op();
   sOp.kind = 13;
   sOp.start = mouse;
   if (open->Anchors() >= 2)
   {
      const ImVec2 f = BoxScreen(doc, *l, open->pts[0], open->pts[1]);
      if (std::hypot(mouse.x - f.x, mouse.y - f.y) < tok::view2d_pen_click_limit)
      {
         open->closed = true;
         sAnchor = 0;
         Touch();
         return;
      }
   }
   const ImVec2 b = BoxPt(doc, *l, sMouseDoc);
   open->pts.insert(open->pts.end(), { b.x, b.y, b.x, b.y, b.x, b.y });
   sAnchor = open->Anchors() - 1;
   Touch();
}

void PenDrag(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   std::vector<Shape>* items = Items(l);
   if (items == nullptr || sPenItem < 0 || sPenItem >= (int)items->size())
      return;
   Shape& s = (*items)[sPenItem];
   if (sAnchor < 0 || sAnchor >= s.Anchors() || std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) < tok::view2d_pen_drag_limit)
      return;
   float* p = &s.pts[(size_t)sAnchor * 6];
   const ImVec2 b = BoxPt(doc, *l, sMouseDoc);
   p[4] = b.x;
   p[5] = b.y;
   p[2] = 2.0f * p[0] - b.x;
   p[3] = 2.0f * p[1] - b.y;
   Touch();
}

// The item under the pointer: the picked item's anchors, handles, corners and curve segments first, then any item's body, top first.

int HitItem(Scene2DNode* doc, const Layer& l, const std::vector<Shape>& items, ImVec2 mouse, int& anchor, int& part)
{
   auto near = [&](float bx, float by) {
      const ImVec2 q = BoxScreen(doc, l, bx, by);
      return std::hypot(mouse.x - q.x, mouse.y - q.y) < tok::view2d_hit_item_limit;
   };
   if (l.id == sItemLayer && sItem >= 0 && sItem < (int)items.size())
   {
      const Shape& s = items[sItem];
      if (s.type == Shape::kPath)
      {
         const int n = s.Anchors();
         for (int i = 0; i < n; i++)
            for (int k = 0; k < 3; k++)
               if (near(s.pts[(size_t)i * 6 + k * 2], s.pts[(size_t)i * 6 + k * 2 + 1]))
               {
                  anchor = i;
                  part = k;
                  return sItem;
               }
         const int segs = s.closed ? n : n - 1;
         float bestD = tok::view2d_hit_item_limit;
         int bestSeg = -1;
         float bestT = 0.5f;
         for (int i = 0; i < segs; i++)
         {
            const int j = (i + 1) % n;
            const float* a = &s.pts[(size_t)i * 6];
            const float* b = &s.pts[(size_t)j * 6];
            ImVec2 prev = BoxScreen(doc, l, a[0], a[1]);
            for (int st = 1; st <= 16; st++)
            {
               const float t = (float)st / 16.0f, u = 1.0f - t;
               const float bx = u * u * u * a[0] + 3 * u * u * t * a[4] + 3 * u * t * t * b[2] + t * t * t * b[0];
               const float by = u * u * u * a[1] + 3 * u * u * t * a[5] + 3 * u * t * t * b[3] + t * t * t * b[1];
               const ImVec2 cur = BoxScreen(doc, l, bx, by);
               const float sx = cur.x - prev.x, sy = cur.y - prev.y;
               const float len2 = sx * sx + sy * sy;
               const float proj = len2 > 1e-4f ? std::clamp(((mouse.x - prev.x) * sx + (mouse.y - prev.y) * sy) / len2, 0.0f, 1.0f) : 0.0f;
               const float d = std::hypot(mouse.x - (prev.x + sx * proj), mouse.y - (prev.y + sy * proj));
               if (d < bestD)
               {
                  bestD = d;
                  bestSeg = i;
                  bestT = ((float)(st - 1) + proj) / 16.0f;
               }
               prev = cur;
            }
         }
         if (bestSeg >= 0)
         {
            anchor = bestSeg;
            part = 5;
            sSegT = bestT;
            return sItem;
         }
      }
      else
      {
         const float cx[4] = { s.x0, s.x1, s.x1, s.x0 }, cy[4] = { s.y0, s.y0, s.y1, s.y1 };
         for (int c = 0; c < (s.type == Shape::kLine ? 2 : 4); c++)
         {
            const float hx = s.type == Shape::kLine ? (c == 0 ? s.x0 : s.x1) : cx[c];
            const float hy = s.type == Shape::kLine ? (c == 0 ? s.y0 : s.y1) : cy[c];
            if (near(hx, hy))
            {
               anchor = c;
               part = 3;
               return sItem;
            }
         }
      }
   }
   const ImVec2 b = BoxPt(doc, l, ToDoc(doc, mouse));
   const float pad = tok::view2d_pad_ratio / std::max(tok::view2d_hit_min, sZoom);
   for (int i = (int)items.size() - 1; i >= 0; i--)
   {
      float lo[2], hi[2];
      // The item itself, not its box: a ring's hole and the space beside a diagonal line reach what is below.
      if (Scene2DNode::ShapeBounds(items[i], lo, hi) && b.x >= lo[0] - pad && b.x <= hi[0] + pad && b.y >= lo[1] - pad && b.y <= hi[1] + pad &&
          (items[i].type == Shape::kSvg || Scene2DNode::ShapeHit(items[i], b.x, b.y, pad)))
      {
         anchor = -1;
         part = 4;
         return i;
      }
   }
   return -1;
}

void NodeClick(Scene2DNode* doc, ImVec2 mouse)
{
   Layer* l = Active(doc);
   std::vector<Shape>* items = Items(l);
   int anchor = -1, part = 0;
   int hit = items != nullptr ? HitItem(doc, *l, *items, mouse, anchor, part) : -1;
   if (hit < 0)
   {
      // Another vector layer under the pointer becomes the one edited.
      Layer* o = doc->FindLayer(HitLayer(doc, sMouseDoc));
      if (o != nullptr && o->kind == Kind::Vector && o != l)
      {
         SelectOnly(o->id);
         sVecTarget = 0;
         l = o;
         items = Items(l);
         hit = HitItem(doc, *l, *items, mouse, anchor, part);
      }
   }
   if (hit < 0)
   {
      sItem = -1;
      return;
   }
   sItem = hit;
   sItemLayer = l->id;
   Shape& s = (*items)[hit];
   if (part == 5 && ImGui::GetIO().KeyAlt && s.type == Shape::kPath && anchor >= 0 && anchor < s.Anchors())
   {
      // Alt-click on a path segment inserts a new split anchor at the cursor.
      PushUndoCheckpoint("Insert point");
      const int inserted = Scene2DNode::SplitSegment(s, anchor, sSegT);
      if (inserted >= 0)
      {
         anchor = inserted;
         part = 0;
         Touch();
      }
   }
   else if (part == 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && s.type == Shape::kPath && anchor >= 0 && anchor < s.Anchors())
   {
      PushUndoCheckpoint("Toggle smooth point");
      float* p = &s.pts[(size_t)anchor * 6];
      const bool wasSmooth = std::hypot(p[2] - p[0], p[3] - p[1]) > 0.5f || std::hypot(p[4] - p[0], p[5] - p[1]) > 0.5f;
      if (wasSmooth)
      {
         p[2] = p[4] = p[0];
         p[3] = p[5] = p[1];
      }
      else
      {
         const int n = s.Anchors();
         const int prev = (anchor - 1 + n) % n, next = (anchor + 1) % n;
         const float dx = s.pts[(size_t)next * 6] - s.pts[(size_t)prev * 6];
         const float dy = s.pts[(size_t)next * 6 + 1] - s.pts[(size_t)prev * 6 + 1];
         const float dl = std::max(1.0f, std::hypot(dx, dy));
         const float lPrev = std::hypot(p[0] - s.pts[(size_t)prev * 6], p[1] - s.pts[(size_t)prev * 6 + 1]);
         const float lNext = std::hypot(s.pts[(size_t)next * 6] - p[0], s.pts[(size_t)next * 6 + 1] - p[1]);
         const float hLen = std::max(8.0f, std::min(lPrev, lNext) * 0.35f);
         p[2] = p[0] - dx / dl * hLen;
         p[3] = p[1] - dy / dl * hLen;
         p[4] = p[0] + dx / dl * hLen;
         p[5] = p[1] + dy / dl * hLen;
      }
      Touch();
      return;
   }
   else if (ImGui::GetIO().KeyAlt && part == 0 && s.type == Shape::kPath)
   {
      // Alt-click on an anchor makes it a corner.
      PushUndoCheckpoint("Corner point");
      float* p = &s.pts[(size_t)anchor * 6];
      p[2] = p[4] = p[0];
      p[3] = p[5] = p[1];
      Touch();
      return;
   }
   PushUndoCheckpoint(part == 4 ? "Move shape" : "Edit path");
   sOp = Op();
   sOp.kind = 14;
   sOp.start = mouse;
   sOp.docStart = sMouseDoc;
   sAnchor = anchor;
   sPart = part;
   sItem0 = s;
}

void NodeDrag(Scene2DNode* doc)
{
   Layer* l = Active(doc);
   Shape* s = PickedItem(doc);
   if (l == nullptr || s == nullptr)
      return;
   const ImVec2 a = BoxPt(doc, *l, sOp.docStart), b = BoxPt(doc, *l, sMouseDoc);
   const float dx = b.x - a.x, dy = b.y - a.y;
   *s = sItem0;
   if (sPart == 4)
   {
      s->x0 += dx;
      s->x1 += dx;
      s->y0 += dy;
      s->y1 += dy;
      for (size_t i = 0; i < s->pts.size(); i++)
         s->pts[i] += (i % 2) == 0 ? dx : dy;
   }
   else if (sPart == 3)
   {
      if (s->type == Shape::kLine)
      {
         (sAnchor == 0 ? s->x0 : s->x1) += dx;
         (sAnchor == 0 ? s->y0 : s->y1) += dy;
      }
      else
      {
         (sAnchor == 0 || sAnchor == 3 ? s->x0 : s->x1) += dx;
         (sAnchor < 2 ? s->y0 : s->y1) += dy;
      }
   }
   else if (sPart == 5 && sAnchor >= 0 && sAnchor < s->Anchors())
   {
      const int n = s->Anchors(), j = (sAnchor + 1) % n;
      const float w1 = std::max(0.2f, 1.0f - sSegT) * 1.4f, w2 = std::max(0.2f, sSegT) * 1.4f;
      s->pts[(size_t)sAnchor * 6 + 4] += dx * w1;
      s->pts[(size_t)sAnchor * 6 + 5] += dy * w1;
      s->pts[(size_t)j * 6 + 2] += dx * w2;
      s->pts[(size_t)j * 6 + 3] += dy * w2;
   }
   else if (sAnchor >= 0 && sAnchor < s->Anchors())
   {
      float* p = &s->pts[(size_t)sAnchor * 6];
      if (sPart == 0)
         for (int k = 0; k < 6; k++)
            p[k] += (k % 2) == 0 ? dx : dy;
      else
      {
         const int h = sPart == 1 ? tok::view2d_else_h_sm : tok::view2d_else_h_lg, o = sPart == 1 ? 4 : 2;
         p[h] += dx;
         p[h + 1] += dy;
         // The opposite handle turns with it, keeping its length; Alt breaks the pair.
         const float ol = std::hypot(p[o] - p[0], p[o + 1] - p[1]), hl = std::hypot(p[h] - p[0], p[h + 1] - p[1]);
         if (!ImGui::GetIO().KeyAlt && ol > 1e-3f && hl > 1e-3f)
         {
            p[o] = p[0] - (p[h] - p[0]) / hl * ol;
            p[o + 1] = p[1] - (p[h + 1] - p[1]) / hl * ol;
         }
      }
   }
   Touch();
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

void DrawVectorOverlay(ImDrawList* dl, Scene2DNode* doc, ImVec2 mouse, bool hovered)
{
   Layer* l = Active(doc);
   std::vector<Shape>* items = Items(l);
   if (items == nullptr)
      return;
   std::vector<std::vector<float>> lines;
   const ImU32 white = tok::U32(tok::canvas_ink);
   for (int i = 0; i < (int)items->size(); i++)
   {
      const Shape& s = (*items)[i];
      const bool picked = i == sItem && l->id == sItemLayer;
      Scene2DNode::Outline(s, lines);
      for (const auto& ln : lines)
      {
         std::vector<ImVec2> q;
         for (size_t k = 0; k + 1 < ln.size(); k += 2)
            q.push_back(BoxScreen(doc, *l, ln[k], ln[k + 1]));
         if (q.size() >= tok::view2d_vector_overlay_limit)
            dl->AddPolyline(q.data(), (int)q.size(), Hex(kOutline, picked ? 1.0f : tok::view2d_vector_overlay_line_alpha_sm), ImDrawFlags_None, picked ? tok::view2d_vector_overlay_stroke : 1.0f);
      }
      if (!picked)
         continue;
      auto dot = [&](float bx, float by, bool square) {
         const ImVec2 p = BoxScreen(doc, *l, bx, by);
         if (square)
         {
            dl->AddRectFilled(ImVec2(p.x - tok::view2d_vector_overlay_gap, p.y - tok::view2d_vector_overlay_gap), ImVec2(p.x + tok::view2d_vector_overlay_gap, p.y + tok::view2d_vector_overlay_gap), white);
            dl->AddRect(ImVec2(p.x - tok::view2d_vector_overlay_gap, p.y - tok::view2d_vector_overlay_gap), ImVec2(p.x + tok::view2d_vector_overlay_gap, p.y + tok::view2d_vector_overlay_gap), Hex(kOutline));
         }
         else
         {
            dl->AddCircleFilled(p, tok::view2d_vector_overlay_r, Hex(kOutline));
         }
      };
      if (s.type == Shape::kPath)
         for (int a = 0; a < s.Anchors(); a++)
         {
            const float* p = &s.pts[(size_t)a * 6];
            for (int k = 1; k < 3; k++)
               if (std::fabs(p[k * 2] - p[0]) + std::fabs(p[k * 2 + 1] - p[1]) > 0.01f)
               {
                  dl->AddLine(BoxScreen(doc, *l, p[0], p[1]), BoxScreen(doc, *l, p[k * 2], p[k * 2 + 1]), Hex(kOutline, tok::view2d_vector_overlay_line_alpha_lg));
                  dot(p[k * 2], p[k * 2 + 1], false);
               }
            dot(p[0], p[1], true);
         }
      else if (s.type == Shape::kLine)
      {
         dot(s.x0, s.y0, true);
         dot(s.x1, s.y1, true);
      }
      else
      {
         dot(s.x0, s.y0, true);
         dot(s.x1, s.y0, true);
         dot(s.x1, s.y1, true);
         dot(s.x0, s.y1, true);
      }
   }
   // The pen's next segment follows the pointer.
   if (sTool == kPen && hovered && sOp.kind == 0 && l->id == sItemLayer && sPenItem >= 0 && sPenItem < (int)items->size())
   {
      const Shape& s = (*items)[sPenItem];
      if (s.Anchors() > 0 && !s.closed)
      {
         const float* p = &s.pts[(size_t)(s.Anchors() - 1) * 6];
         dl->AddLine(BoxScreen(doc, *l, p[0], p[1]), mouse, Hex(kOutline, tok::view2d_vector_overlay_line_alpha_md), tok::view2d_line_stroke_sm);
      }
   }
}

   // ui-content-end
} // namespace app::v2d
