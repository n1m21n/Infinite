// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app
{
using json = nlohmann::json;

bool View2DPanelSelfCheckPart2(Scene2DNode*& doc, int& fails)
{
   auto expect = [&](const char* what, bool pass) {
      printf("  [%s] panel: %s\n", pass ? "pass" : "FAIL", what);
      SelfTestFreeRetiredNodes();
      fails += pass ? 0 : 1;
   };
   auto picture = [&](Scene2DNode* d) {
      static int frame = 7000000;
      d->CookIfNeeded(++frame);
      std::vector<uint8_t> px;
      int w = 0, h = 0;
      d->ReadOutput(px, w, h);
      return px;
   };
   const float W = (float)doc->Doc().w, H = (float)doc->Doc().h;
   auto stroke = [&](int id, float x0, float y0, float x1, float y1) {
      BrushEngine::Brush b;
      b.size = 30.0f;
      b.hardness = 1.0f;
      b.color[0] = 1.0f;
      if (doc->BeginPaint(id, 0, b, x0, y0, 1.0f))
      {
         doc->PaintTo(x1, y1, 1.0f);
         doc->EndPaint();
      }
   };
   (void)picture;
   (void)W;
   (void)H;
   (void)stroke;
   {
      static int sParFrame = (1 << 21) + 1 * (1 << 16);
      const int W = doc->Doc().w, H = doc->Doc().h;
      const float red[3] = { 1, 0, 0 }, green[3] = { 0, 1, 0 };
      auto pixel = [&](const std::vector<int>& set, int x, int y, uint8_t out[4]) {
         std::vector<uint8_t> rgba;
         if (!doc->RenderSet(set, ++sParFrame, rgba) || rgba.size() < (size_t)W * H * 4)
            return false;
         std::copy_n(&rgba[((size_t)y * W + x) * 4], 4, out);
         return true;
      };
      auto undoBack = [&]() {
         Undo();
         doc = FindDoc();
         if (doc != nullptr)
            doc->Layers();   // the rebuilt node parses its text on the next frame; the const getters read the parse
         return doc != nullptr;
      };
      auto about = [](float a, float b) { return std::fabs(a - b) < 2.0f; };
      float lo[2], hi[2];
      (void)lo;
      (void)hi;
      (void)pixel;
      (void)undoBack;
      (void)about;
      (void)red;
      (void)green;
      (void)W;
      (void)H;
      // ai-tools 1.7 Lens Blur: 4 px black and white stripes; the top half near (in focus), the bottom half far.
      {
         const int p = doc->AddPaintLayer();
         const float black[3] = { 0, 0, 0 }, white[3] = { 1, 1, 1 };
         doc->SelectRect(0, 0, W, H, Scene2DNode::kSelNew, 0, false);
         doc->FillPixels(p, black, 1.0f);
         for (int x = 0; x < (int)W; x += 8)
         {
            doc->SelectRect((float)x, 0, (float)x + 4, H, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(p, white, 1.0f);
         }
         doc->Deselect();
         const bool keepAuto = Scene2DNode::sLensDepthAuto;
         Scene2DNode::sLensDepthAuto = false;
         Layer& lb = doc->AddLayer(Kind::Adjust, 0, p);
         lb.adjType = Scene2DNode::kAdjLensBlur;
         lb.adjAmt = lb.adjTo = 12.0f;
         lb.adjP = { 0.9f, 0.05f, 0.0f };
         const int lid = lb.id;
         const int iw = (int)W, ih = (int)H;
         std::vector<float> dm((size_t)iw * ih);
         for (int y = 0; y < ih; y++)
            std::fill(dm.begin() + (size_t)y * iw, dm.begin() + (size_t)(y + 1) * iw, y < ih / 2 ? 0.9f : 0.1f);
         doc->SetLensDepth(lid, dm);
         doc->Commit();
         const std::vector<uint8_t> out = picture(doc);
         auto spread = [&](int docY) {   // the row's red min..max away from the edges (the read runs bottom row first)
            const int row = ih - 1 - docY;
            int lo = 255, hi = 0;
            for (int x = 32; x < iw - 32; x++)
            {
               const int v = out.size() == (size_t)iw * ih * 4 ? out[((size_t)row * iw + x) * 4] : 0;
               lo = std::min(lo, v);
               hi = std::max(hi, v);
            }
            return hi - lo;
         };
         expect("ai: lens blur keeps the focus plane sharp", spread(ih / 4) > 220);
         expect("ai: lens blur blurs the far plane", spread(ih * 3 / 4) < 60);
         doc->RemoveLayer(lid);
         doc->LensDepthReset(lid);
         Scene2DNode::sLensDepthAuto = keepAuto;
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // Bug 7: the Eraser on a transparency-locked layer paints the background colour.
      {
         const int p = doc->AddPaintLayer();
         doc->FindLayer(p)->lock = Scene2DNode::kLockAlpha;
         const auto keepTool = sTool;
         sTool = kEraser;
         BrushEngine::Brush b;
         b.mode = BrushEngine::kErase;
         const BrushEngine::Brush e = EraseLocked(doc, p, 0, b);
         doc->FindLayer(p)->lock = 0;
         const BrushEngine::Brush f = EraseLocked(doc, p, 0, b);
         sTool = keepTool;
         expect("parity: eraser on a transparency lock paints the background colour",
                e.mode == BrushEngine::kNormal && e.color[0] == sBg[0] && e.color[1] == sBg[1] && e.color[2] == sBg[2]);
         expect("parity: eraser without the lock still erases", f.mode == BrushEngine::kErase);
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // Bugs 2, 5, 6: group locks reach inside; a new layer goes inside an open group; clipping is inherited and
      // released when its base goes.
      {
         const int a = doc->AddPaintLayer();
         const int g = doc->GroupLayers({ a });
         doc->FindLayer(g)->lock = Scene2DNode::kLockAll;
         doc->Commit();
         const Layer* al = doc->FindLayer(a);
         expect("parity: a locked group locks what is inside", al != nullptr && (LockOf(doc, *al) & Scene2DNode::kLockAll) != 0 && !Movable(doc, *al));
         doc->FindLayer(g)->lock = 0;
         doc->FindLayer(g)->open = true;
         doc->Commit();
         SelectOnly(g);
         sPending.what = Pending::AddPaint;
         RunPending(doc);
         const Layer* n = Active(doc);
         const int nid = n != nullptr ? n->id : 0;
         expect("parity: a new layer goes inside an open group", n != nullptr && n->parent == g);
         int mid = 0, top = 0;
         if (nid != 0)
         {
            // PhotoCraft new_layer_joins_the_group_it_lands_in: "a nid*" + new with a active -> "a N* nid*";
            // with the top clipped layer active -> "... nid* M", M unclipped.
            doc->FindLayer(nid)->clip = true;
            doc->Commit();
            SelectOnly(a);
            sPending.what = Pending::AddPaint;
            RunPending(doc);
            const Layer* m = Active(doc);
            mid = m != nullptr && m->id != a ? m->id : 0;
            expect("parity: a new layer under a clipped one joins its clip group", mid != 0 && doc->FindLayer(mid)->clip);
            SelectOnly(nid);
            sPending.what = Pending::AddPaint;
            RunPending(doc);
            const Layer* t = Active(doc);
            top = t != nullptr && t->id != nid ? t->id : 0;
            expect("parity: a new layer above the top of a clip group stays unclipped", top != 0 && !doc->FindLayer(top)->clip);
            SelectOnly(a);
            DeleteSelected(doc);
            const Layer* nl = doc->FindLayer(nid);
            const Layer* ml = mid != 0 ? doc->FindLayer(mid) : nullptr;
            expect("parity: deleting a clip base releases its clipped layers", nl != nullptr && ml != nullptr && !nl->clip && !ml->clip);
            // Model rules, as PhotoCraft arrange_joins_and_leaves_groups: "B C* U", C forward -> "B U C".
            const int B = doc->AddPaintLayer(), C = doc->AddPaintLayer(B), U = doc->AddPaintLayer(C);
            doc->FindLayer(C)->clip = true;
            doc->MoveLayer(C, U, false);
            expect("parity: a clipped layer moved off its group is let go", !doc->FindLayer(C)->clip);
            // Grouping a base with its clipped layer keeps the clip inside the new group.
            doc->MoveLayer(C, B, false);
            doc->FindLayer(C)->clip = true;
            const int G2 = doc->GroupLayers({ B, C });
            expect("parity: grouping a clip group keeps it", G2 != 0 && doc->FindLayer(C)->clip && !doc->FindLayer(B)->clip);
            // A clipped layer left with nothing below it is let go.
            doc->RemoveLayer(B);
            expect("parity: deleting a base releases the layer clipped to it", doc->FindLayer(C) != nullptr && !doc->FindLayer(C)->clip);
            for (int id : { G2, U })
               if (doc->FindLayer(id) != nullptr)
                  doc->RemoveLayer(id);
            doc->Commit();
         }
         for (int id : { top, mid, nid, a, g })
            if (id != 0 && doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
      // Bug 9: a fill layer made with a selection is masked by it.
      {
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
         doc->Commit();
         sPending.what = Pending::AddFill;
         RunPending(doc);
         const Layer* f = Active(doc);
         expect("parity: a fill layer takes the selection as its mask", f != nullptr && f->kind == Kind::Fill && f->HasPixelMask());
         expect("parity: the selection is dropped once it is the mask", !doc->HasSelection());
         if (f != nullptr && f->kind == Kind::Fill)
            doc->RemoveLayer(f->id);
         doc->Deselect();
         doc->Commit();
         sSel.clear();
      }
      // Bugs 3, 4: Merge keeps the lower layer's blend and the pixels past the canvas.
      {
         const int a = doc->AddPaintLayer();
         doc->FillPixels(a, red, 1.0f);
         const int b = doc->AddPaintLayer(a);
         doc->FillPixels(b, green, 1.0f);
         doc->FindLayer(a)->blend = 2;
         doc->FindLayer(b)->x += (float)W * 0.5f;   // half of it off the right edge
         doc->Commit();
         const int m = doc->MergeLayers({ a, b }, ++sParFrame);
         const Layer* ml = doc->FindLayer(m);
         expect("parity: merge keeps the lower layer's blend", ml != nullptr && ml->blend == 2);
         expect("parity: merge keeps pixels past the canvas", ml != nullptr && ml->pw >= W + W / 2 - 2);
         if (ml != nullptr)
            doc->RemoveLayer(m);
         for (int id : { a, b })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
      // Gradient Map dither (PhotoCraft gradient_map_dither_stays_close): on a grey ramp mapped black to white, dither moves
      // some pixels, none by more than a level.
      {
         const int RW = doc->Doc().w, RH = doc->Doc().h;
         std::vector<uint8_t> ramp((size_t)RW * RH * 4, 255);
         for (int y = 0; y < RH; y++)
            for (int x = 0; x < RW; x++)
            {
               uint8_t* q = &ramp[((size_t)y * RW + x) * 4];
               q[0] = q[1] = q[2] = (uint8_t)(x * 255 / std::max(1, RW - 1));
            }
         const int rp = doc->AddFileLayer(0, "Ramp", 0, 0, RW, RH, ramp);
         Layer& g = doc->AddLayer(Kind::Adjust, 0, rp);
         g.adjType = Scene2DNode::kAdjGradientMap;
         g.adjAmt = g.adjTo = Scene2DNode::AdjDefault(g.adjType);
         const float k0[4] = { 0, 0, 0, 1 }, k1[4] = { 1, 1, 1, 1 };
         std::copy(k0, k0 + 4, g.colorA);
         std::copy(k1, k1 + 4, g.colorB);
         const int gid = g.id;
         doc->Commit();
         static int sGmFrame = 1 << 23;
         std::vector<uint8_t> plain, dith;
         const bool r0 = doc->RenderSet({ rp, gid }, ++sGmFrame, plain);
         if (Layer* gl = doc->FindLayer(gid))
            gl->adjDither = true;
         doc->Commit();
         const bool r1 = doc->RenderSet({ rp, gid }, ++sGmFrame, dith);
         int moved = 0, far = 0;
         for (size_t i = 0; r0 && r1 && i < plain.size() && i < dith.size(); i += 4)
         {
            const int d = std::abs((int)plain[i] - (int)dith[i]);
            moved += d > 0 ? 1 : 0;
            far += d > 1 ? 1 : 0;
         }
         if (!r0 || !r1 || moved == 0 || far > 0)
            fprintf(stderr, "PROBE gradient map dither: render %d %d moved %d far %d\n", (int)r0, (int)r1, moved, far);
         expect("parity: gradient map dither stays close", r0 && r1 && plain.size() == dith.size() && moved > 0 && far == 0);
         doc->RemoveLayer(gid);
         doc->RemoveLayer(rp);
         doc->Commit();
      }
      // Bug 13: Threshold weighs 0.30/0.59/0.11 (green 0.59 sits under 0.65); Hue turns the HSL hue (red +60 = yellow).
      {
         const int p = doc->AddPaintLayer();
         doc->FillPixels(p, green, 1.0f);
         Layer& t = doc->AddLayer(Kind::Adjust, 0, p);
         t.adjType = Scene2DNode::kAdjThreshold;
         t.adjAmt = t.adjTo = 0.65f;
         const int tid = t.id;
         doc->Commit();
         uint8_t c[4] = {};
         expect("parity: threshold uses Photoshop's grey (green is dark at 0.65)", pixel({ p, tid }, 10, 10, c) && c[1] < 40);
         doc->RemoveLayer(tid);
         doc->FillPixels(p, red, 1.0f);
         Layer& h = doc->AddLayer(Kind::Adjust, 0, p);
         h.adjType = Scene2DNode::kAdjHue;
         h.adjAmt = h.adjTo = 60.0f;
         const int hid = h.id;
         doc->Commit();
         expect("parity: hue +60 turns red into yellow", pixel({ p, hid }, 10, 10, c) && c[0] > 240 && c[1] > 240 && c[2] < 15);
         doc->RemoveLayer(hid);
         // Contrast and Levels follow Photoshop's measured curves (PhotoCraft compose tests): contrast +50 takes 64 to
         // 52 and 192 to 204; Levels gamma 2.0 takes 32 to 90 (the shadow toe) and 128 to 181.
         auto toneAt = [&](int type, float amt, int in) {
            const float g[3] = { in / 255.0f, in / 255.0f, in / 255.0f };
            doc->FillPixels(p, g, 1.0f);
            Layer& a = doc->AddLayer(Kind::Adjust, 0, p);
            a.adjType = type;
            a.adjAmt = a.adjTo = amt;
            const int aid = a.id;
            doc->Commit();
            uint8_t o[4] = {};
            const int got = pixel({ p, aid }, 10, 10, o) ? o[1] : -1;
            doc->RemoveLayer(aid);
            doc->Commit();
            return got;
         };
         const int c64 = toneAt(Scene2DNode::kAdjContrast, 0.5f, 64), c192 = toneAt(Scene2DNode::kAdjContrast, 0.5f, 192);
         expect("parity: contrast +50 follows Photoshop's S-curve", std::abs(c64 - 52) <= 3 && std::abs(c192 - 204) <= 3);
         const int l32 = toneAt(Scene2DNode::kAdjLevels, 2.0f, 32), l128 = toneAt(Scene2DNode::kAdjLevels, 2.0f, 128);
         expect("parity: levels gamma 2 has Photoshop's shadow toe", std::abs(l32 - 90) <= 4 && std::abs(l128 - 181) <= 4);
         // Black & White, Photoshop's defaults: red reads 102 (reds 40%), yellow 153 (yellows 60%).
         auto bwOf = [&](const float col[3]) {
            doc->FillPixels(p, col, 1.0f);
            Layer& a = doc->AddLayer(Kind::Adjust, 0, p);
            a.adjType = Scene2DNode::kAdjBlackWhite;
            a.adjAmt = a.adjTo = 1.0f;
            a.adjP = Scene2DNode::AdjParamDefault(Scene2DNode::kAdjBlackWhite);
            const int aid = a.id;
            doc->Commit();
            uint8_t o[4] = {};
            const int got = pixel({ p, aid }, 10, 10, o) ? o[0] : -1;
            doc->RemoveLayer(aid);
            doc->Commit();
            return got;
         };
         const float yel[3] = { 1.0f, 1.0f, 0.0f };
         const int bwr = bwOf(red), bwy = bwOf(yel);
         expect("parity: black & white weighs red 40% and yellow 60%", std::abs(bwr - 102) <= 3 && std::abs(bwy - 153) <= 3);
         // Black & White's tint against Photoshop 27.11 (PhotoCraft black_white_tint_matches_photoshop): tint, grey in,
         // Photoshop's RGB out, within 2.5 levels.
         {
            struct T { int tint[3]; int grey; int want[3]; };
            const T table[] = { { { 255, 0, 0 }, 24, { 81, 1, 1 } }, { { 255, 0, 0 }, 120, { 255, 64, 64 } },
                                { { 255, 0, 0 }, 240, { 255, 235, 235 } }, { { 0xe1, 0xd3, 0xb3 }, 120, { 133, 119, 87 } },
                                { { 0xe1, 0xd3, 0xb3 }, 24, { 33, 24, 1 } }, { { 0x40, 0x20, 0x10 }, 120, { 144, 112, 96 } } };
            bool all = true;
            for (const T& t : table)
            {
               const float gv = t.grey / 255.0f, gc[3] = { gv, gv, gv };
               doc->FillPixels(p, gc, 1.0f);
               Layer& a = doc->AddLayer(Kind::Adjust, 0, p);
               a.adjType = Scene2DNode::kAdjBlackWhite;
               a.adjAmt = a.adjTo = 1.0f;
               a.adjP = Scene2DNode::AdjParamDefault(Scene2DNode::kAdjBlackWhite);
               a.adjP[6] = 1.0f;
               for (int i = 0; i < 3; i++)
                  a.colorA[i] = t.tint[i] / 255.0f;
               a.colorA[3] = 1.0f;
               const int aid = a.id;
               doc->Commit();
               uint8_t o[4] = {};
               const bool got = pixel({ p, aid }, 10, 10, o);
               bool near = got;
               for (int i = 0; i < 3; i++)
                  near = near && std::abs((int)o[i] - t.want[i]) <= 3;
               if (!near)
                  fprintf(stderr, "PROBE bw tint %02x%02x%02x grey %d: got %d %d %d want %d %d %d\n", t.tint[0], t.tint[1], t.tint[2], t.grey, o[0],
                          o[1], o[2], t.want[0], t.want[1], t.want[2]);
               all = all && near;
               doc->RemoveLayer(aid);
               doc->Commit();
            }
            expect("parity: black white tint matches photoshop", all);
         }
         // Colour Overlay ignores Fill but not Opacity (PhotoCraft color_overlay_ignores_fill_opacity_but_not_opacity).
         {
            doc->FillPixels(p, red, 1.0f);
            Layer* pl = doc->FindLayer(p);
            pl->fx[Scene2DNode::kFxOverlay] = Scene2DNode::FxDefault(Scene2DNode::kFxOverlay);
            pl->fx[Scene2DNode::kFxOverlay].on = true;
            const float gc[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
            std::copy(gc, gc + 4, pl->fx[Scene2DNode::kFxOverlay].c);
            pl->fill = 0.0f;
            doc->Commit();
            uint8_t o[4] = {};
            expect("parity: colour overlay shows at fill 0", pixel({ p }, 10, 10, o) && o[1] > 240 && o[0] < 15);
            pl = doc->FindLayer(p);
            pl->fx[Scene2DNode::kFxOverlay].on = false;
            pl->fill = 1.0f;
            doc->Commit();
         }
         // Colour Balance, Preserve Luminosity: shadows red +50 blue +50 on grey 128 reads 128/97/128 in Photoshop.
         const float grey[3] = { 128.0f / 255.0f, 128.0f / 255.0f, 128.0f / 255.0f };
         doc->FillPixels(p, grey, 1.0f);
         Layer& cb = doc->AddLayer(Kind::Adjust, 0, p);
         cb.adjType = Scene2DNode::kAdjColorBalance;
         cb.adjAmt = cb.adjTo = 1.0f;
         cb.adjP.assign(9, 0.0f);
         cb.adjP[0] = cb.adjP[2] = 0.5f;
         const int cbid = cb.id;
         doc->Commit();
         expect("parity: colour balance matches Photoshop (shadows R+50 B+50 on grey)",
                pixel({ p, cbid }, 10, 10, c) && std::abs(c[0] - 128) <= 3 && std::abs(c[1] - 97) <= 3 && std::abs(c[2] - 128) <= 3);
         doc->RemoveLayer(cbid);
         doc->RemoveLayer(p);
         doc->Commit();
      }
      // Anti-alias: an ellipse marquee's edge is about one pixel of coverage, not a 6 px blur; the rectangle stays crisp.
      {
         doc->SelectRect(100.3f, 100.3f, 300.7f, 200.7f, Scene2DNode::kSelNew, 0, true, true);
         const std::vector<uint8_t>& m = doc->SelectionPixels();
         const int rowY = H - 1 - 150;
         int soft = 0;
         for (int x = 60; x < 340 && !m.empty(); x++)
         {
            const uint8_t v = m[(size_t)rowY * W + x];
            soft += v > 0 && v < 255;
         }
         expect("parity: an anti-aliased ellipse has a one-pixel edge", soft >= 1 && soft <= 4);
         doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false, true);
         const std::vector<uint8_t>& r = doc->SelectionPixels();
         int rsoft = 0;
         for (uint8_t v : r)
            rsoft += v > 0 && v < 255;
         expect("parity: an anti-aliased rectangle stays crisp", rsoft == 0);
         // Border is a ring by true distance: round outside the corners, not a square window.
         doc->SelectRect(100, 100, 300, 300, Scene2DNode::kSelNew, 0, false);
         doc->ModifySelection(3, 20);
         expect("parity: border is round at the corners",
                doc->SelectionAt(94, 94) > 0.5f && doc->SelectionAt(91, 91) < 0.5f && doc->SelectionAt(200, 95) > 0.5f &&
                    doc->SelectionAt(200, 200) < 0.5f);
         doc->Deselect();
      }
      // Polygon and star take a corner radius (Photoshop): the diamond's top tip is cut round.
      {
         Layer& vl = doc->AddLayer(Kind::Vector, 0, 0);
         const int vid = vl.id;
         Scene2DNode::Shape s;
         s.type = Scene2DNode::Shape::kPolygon;
         s.sides = 4;
         s.x0 = s.y0 = 100;
         s.x1 = s.y1 = 300;
         s.fillC[0] = 1.0f;
         vl.shapes.push_back(s);
         doc->Commit();
         uint8_t a0[4] = {}, a1[4] = {}, m[4] = {};
         const bool sharp = pixel({ vid }, 200, 104, a0) && a0[3] > 128;
         if (Layer* vv = doc->FindLayer(vid))
            vv->shapes[0].radius = 40.0f;
         doc->Commit();
         expect("parity: a polygon's corner radius rounds its tips",
                sharp && pixel({ vid }, 200, 104, a1) && a1[3] < 64 && pixel({ vid }, 200, 200, m) && m[3] > 200);
         doc->RemoveLayer(vid);
         doc->Commit();
      }
      // Gradient strokes (PhotoCraft vector_cmds gradient_stroke_round_trips_every_gradient_field): kind, angle and
      // stops survive save and load, paint left to right across the item's box, and the agent's strokeGradient sets them.
      {
         Layer& vl = doc->AddLayer(Kind::Vector, 0, 0);
         const int vid = vl.id;
         Scene2DNode::Shape s;
         s.type = Scene2DNode::Shape::kRect;
         s.x0 = s.y0 = 100;
         s.x1 = s.y1 = 300;
         s.fillOn = false;
         s.strokeOn = true;
         s.width = 20.0f;
         s.strokeType = 1;
         s.strokeAngle = 0.0f;
         Scene2DNode::GradStop r, b;
         r.c[0] = 1.0f;
         r.c[1] = r.c[2] = 0.0f;
         b.t = 1.0f;
         b.c[0] = b.c[1] = 0.0f;
         b.c[2] = 1.0f;
         s.strokeStops = { r, b };
         vl.shapes.push_back(s);
         doc->Commit();
         uint8_t left[4] = {}, right[4] = {}, inner[4] = {};
         const bool painted = pixel({ vid }, 100, 200, left) && pixel({ vid }, 300, 200, right) && pixel({ vid }, 200, 200, inner) &&
                              left[3] > 200 && right[3] > 200 && left[0] > left[2] + 100 && right[2] > right[0] + 100 && inner[3] < 32;
         const std::string text = doc->DocText();
         doc->SetDocText("");
         doc->Layers();
         doc->SetDocText(text);
         doc->Layers();
         const Layer* back = doc->FindLayer(vid);
         const bool kept = back != nullptr && back->shapes.size() == 1 && back->shapes[0].strokeType == 1 &&
                           back->shapes[0].strokeAngle == 0.0f && back->shapes[0].strokeStops == s.strokeStops;
         std::vector<Scene2DNode::Shape> agent(1, s);
         agent[0].strokeType = 0;
         agent[0].strokeStops.clear();
         V2PathStyle(nlohmann::json::parse(R"({"strokeGradient": {"kind": "conical", "angle": 30, "stops": [[1, "#0000ff"], [0, "#ff0000"]]}})"), agent);
         const bool parsed = agent[0].strokeType == 4 && agent[0].strokeAngle == 30.0f && agent[0].strokeStops.size() == 2 &&
                             agent[0].strokeStops[0].t == 0.0f && agent[0].strokeStops[0].c[0] > 0.99f && agent[0].strokeOn;
         fprintf(stderr, "PROBE gradient stroke: left %d %d %d right %d %d %d inner a %d kept %d parsed %d\n", left[0], left[1], left[2], right[0],
                 right[1], right[2], inner[3], (int)kept, (int)parsed);
         expect("parity: gradient stroke round trips every gradient field", painted && kept && parsed);
         doc->RemoveLayer(vid);
         doc->Commit();
      }
      // Triangle (PhotoCraft triangle_box_geometry): fills its box, apex at the top centre whichever way it was
      // dragged; a corner radius rounds each corner with arcs tangent to both sides.
      {
         using Sh = Scene2DNode::Shape;
         auto anchors = [](Sh t)
         {
            std::vector<float> a;
            if (Scene2DNode::ShapeToPath(t))
               for (int i = 0; i < t.Anchors(); i++)
                  a.insert(a.end(), { t.pts[(size_t)i * 6], t.pts[(size_t)i * 6 + 1] });
            return a;
         };
         auto near = [](const std::vector<float>& a, float x, float y)
         {
            for (size_t i = 0; i + 1 < a.size(); i += 2)
               if (std::fabs(a[i] - x) < 0.01f && std::fabs(a[i + 1] - y) < 0.01f)
                  return true;
            return false;
         };
         Sh t;
         t.type = Sh::kTriangle;
         t.x0 = 100, t.y0 = 100, t.x1 = 300, t.y1 = 200;
         const std::vector<float> big = anchors(t);
         expect("triangle: fills its box, apex at the top centre",
                big.size() == 6 && near(big, 200, 100) && near(big, 300, 200) && near(big, 100, 200));
         Sh neg = t;
         std::swap(neg.x0, neg.x1);
         std::swap(neg.y0, neg.y1);
         expect("triangle: a box dragged backwards gives the same triangle, apex up", anchors(neg) == big);
         Sh round = t;
         round.radius = 20.0f;
         const std::vector<float> r = anchors(round);
         expect("triangle: a corner radius rounds with tangent arcs", near(r, 214.142f, 114.142f) && near(r, 185.858f, 114.142f) &&
                                                                       near(r, 251.716f, 200.0f) && near(r, 265.858f, 165.858f));
         Layer& vl = doc->AddLayer(Kind::Vector, 0, 0);
         const int vid = vl.id;
         t.fillC[0] = 1.0f;
         vl.shapes.push_back(t);
         doc->Commit();
         uint8_t a0[4] = {}, a1[4] = {}, a2[4] = {};
         expect("triangle: the base corners are filled, above the edge is empty",
                pixel({ vid }, 298, 199, a0) && a0[3] > 200 && pixel({ vid }, 102, 199, a1) && a1[3] > 200 &&
                    pixel({ vid }, 110, 110, a2) && a2[3] < 4);
         // PhotoCraft triangle_box_geometry / triangle_history_names: the stored shape is what the preview draws; edits of
         // the radius or box keep the live triangle (sides and star ratio mean nothing to it); hostile radii and boxes stay
         // finite; a three-sided polygon stays inscribed in its ellipse; undo and redo give the same outline.
         {
            Shape& st = doc->FindLayer(vid)->shapes[0];
            const bool agree = anchors(st) == big && st.type == Sh::kTriangle;
            st.radius = 20.0f;
            st.x0 = 10, st.y0 = 10, st.x1 = 60, st.y1 = 90;
            const std::vector<float> e0 = anchors(st);
            st.sides = 7;
            st.inner = 0.3f;
            const bool keeps = st.type == Sh::kTriangle && st.radius == 20.0f && anchors(st) == e0;
            expect("parity: the preview and the measured boxes agree", agree);
            expect("parity: editing the radius or the box keeps the triangle", keeps);
            bool finiteR = true;
            for (float rr : { -5.0f, 1e30f, NAN, INFINITY })
            {
               Sh h = t;
               h.radius = rr;
               for (float v : anchors(h))
                  finiteR = finiteR && std::isfinite(v);
            }
            bool finiteB = true;
            const float boxes[][4] = { { 0, 0, 1e30f, 1e30f }, { 1e30f, 1e30f, 10, 10 }, { 5, 5, 5, 5 }, { 5, 5, 5, 55 }, { 5, 5, 55, 5 } };
            for (const auto& bx : boxes)
            {
               Sh h = t;
               h.radius = 20.0f;
               h.x0 = bx[0], h.y0 = bx[1], h.x1 = bx[2], h.y1 = bx[3];
               for (float v : anchors(h))
                  finiteB = finiteB && std::isfinite(v);
            }
            fprintf(stderr, "PROBE triangle hostile: radii %d boxes %d agree %d keeps %d\n", (int)finiteR, (int)finiteB, (int)agree, (int)keeps);
            expect("parity: hostile radii never panic", finiteR);
            expect("parity: hostile boxes never panic", finiteB);
            Sh poly = t;
            poly.type = Sh::kPolygon;
            poly.sides = 3;
            poly.radius = 0.0f;
            const std::vector<float> pa = anchors(poly);
            fprintf(stderr, "PROBE three sided polygon: %zu anchors %.3f,%.3f %.3f,%.3f\n", pa.size() / 2, pa.size() > 1 ? pa[0] : 0.0f,
                    pa.size() > 1 ? pa[1] : 0.0f, pa.size() > 3 ? pa[2] : 0.0f, pa.size() > 3 ? pa[3] : 0.0f);
            doc->Commit();
            const std::vector<float> before = anchors(doc->FindLayer(vid)->shapes[0]);
            PushUndoCheckpoint(RadiusEditName(&doc->FindLayer(vid)->shapes[0]));
            doc->FindLayer(vid)->shapes[0].radius = 5.0f;
            doc->Commit();
            const std::vector<float> after = anchors(doc->FindLayer(vid)->shapes[0]);
            Undo();
            doc = FindDoc();
            const bool undone = doc->FindLayer(vid) != nullptr && anchors(doc->FindLayer(vid)->shapes[0]) == before;
            Redo();
            doc = FindDoc();
            const bool redone = doc->FindLayer(vid) != nullptr && anchors(doc->FindLayer(vid)->shapes[0]) == after;
            expect("parity: a three sided polygon and undo are unchanged",
                   pa.size() == 6 && near(pa, 200.0f, 100.0f) && near(pa, 286.603f, 175.0f) && near(pa, 113.397f, 175.0f) && undone && redone);
            Sh star3 = t;
            star3.type = Sh::kStar;
            star3.sides = 3;
            Sh poly5 = poly;
            poly5.sides = 5;
            const bool names = std::string(ShapeDrawName(6, true)) == "Triangle Tool" && std::string(ShapeDrawName(6, false)) == "Draw shape" &&
                               std::string(ShapeDrawName(3, true)) == "Draw shape" && std::string(RadiusEditName(&t)) == "Change Rounded Triangle" &&
                               RadiusEditName(&star3) == nullptr && RadiusEditName(&poly) == nullptr && RadiusEditName(&poly5) == nullptr &&
                               RadiusEditName(nullptr) == nullptr;
            expect("parity: a shape mode triangle is one step named triangle tool", std::string(ShapeDrawName(6, true)) == "Triangle Tool");
            expect("parity: rounding a live triangle is change rounded triangle", std::string(RadiusEditName(&t)) == "Change Rounded Triangle");
            expect("parity: other edits and other shapes keep edit shape", names);
            expect("parity: without the tool the commands keep their own names", std::string(ShapeDrawName(6, false)) == "Draw shape");
         }
         doc->RemoveLayer(vid);
         doc->Commit();
      }
      // Soft shapes (PhotoCraft soft_shape_tests): a black fill with a square vector mask at 50..150. Feather is a
      // Gaussian of sigma = Feather (Photoshop's measured 10 px ramp, within 2 levels); Density 50 % shows the
      // fill at half beyond the path and full inside; the defaults leave the hard edge.
      {
         Layer& fl = doc->AddLayer(Kind::Fill, 0);
         const int fid = fl.id;
         for (int c = 0; c < 3; c++)
            fl.colorA[c] = 0.0f;
         Scene2DNode::Shape q;
         q.type = Scene2DNode::Shape::kRect;
         q.x0 = q.y0 = 50;
         q.x1 = q.y1 = 150;
         fl.hasVMask = true;
         fl.vmask.push_back(q);
         doc->Commit();
         auto alphaAt = [&](int x, int y) {
            uint8_t p[4] = {};
            return pixel({ fid }, x, y, p) ? (int)p[3] : -1;
         };
         const bool hard = alphaAt(49, 100) == 0 && alphaAt(50, 100) == 255 && alphaAt(149, 100) == 255 && alphaAt(150, 100) == 0 &&
                           alphaAt(100, 10) == 0;
         expect("soft shape: the defaults keep the hard edge", hard);
         const int ps[15] = { 249, 242, 232, 216, 195, 170, 142, 113, 85, 60, 39, 23, 13, 6, 2 };   // Photoshop, grey on white
         if (Layer* f = doc->FindLayer(fid))
            f->vmaskFeather = 10.0f;
         doc->Commit();
         int dev = 0;
         for (int i = 0; i < 15; i++)
            dev = std::max(dev, std::abs((255 - alphaAt(30 + 3 * i, 100)) - ps[i]));
         expect("soft shape: a 10 px feather matches Photoshop's ramp", dev <= 2 && alphaAt(100, 100) == 255);
         if (Layer* f = doc->FindLayer(fid))
            f->vmaskFeather = 0.0f, f->vmaskDensity = 0.5f;
         doc->Commit();
         auto half = [](int v) { return v >= 126 && v <= 129; };
         expect("soft shape: Density 50% shows the fill at half beyond the path, full inside",
                half(alphaAt(20, 100)) && half(alphaAt(49, 100)) && half(alphaAt(100, 10)) && alphaAt(50, 100) == 255 &&
                    alphaAt(149, 100) == 255);
         doc->RemoveLayer(fid);
         doc->Commit();
      }
      // A soft shape layer (PhotoCraft soft_shape_tests on a shape layer): Density and Feather soften the fill only, the
      // stroke stays crisp; the layer covers the soft fill; hostile values render; the frame is the hard fill's painted
      // pixels (a subtracted margin left out), found in a bounded number of strip scans.
      {
         using Sh = Scene2DNode::Shape;
         Layer& vl = doc->AddLayer(Kind::Vector, 0, 0);
         const int vid = vl.id;
         Sh q;
         q.type = Sh::kRect;
         q.x0 = q.y0 = 50;
         q.x1 = q.y1 = 150;
         q.fillC[0] = q.fillC[1] = q.fillC[2] = 0.0f;
         q.strokeOn = true;
         q.width = 4.0f;
         q.strokeC[0] = 1.0f, q.strokeC[1] = q.strokeC[2] = 0.0f;
         vl.shapes.push_back(q);
         vl.shapeDensity = 0.5f;
         vl.shapeFeather = 10.0f;
         doc->Commit();
         uint8_t p[4] = {};
         bool crisp = true;
         for (int x : { 48, 49, 50, 51 })
            crisp = crisp && pixel({ vid }, x, 100, p) && p[0] > 250 && p[1] < 4 && p[3] > 250;
         // 10 px out: 50 % density plus half of the feather's 16 % = about 58 % black.
         const bool out40 = pixel({ vid }, 40, 100, p) && std::abs((int)p[3] - 148) <= 12 && p[0] < 8;
         fprintf(stderr, "PROBE soft shape stroke: crisp %d x40 alpha %d\n", (int)crisp, (int)p[3]);
         expect("parity: soft shape keeps its stroke crisp", crisp && out40);
         float lo[2], hi[2];
         uint8_t c0[4] = {}, c1[4] = {};
         const bool cover = doc->Bounds(vid, lo, hi) && lo[0] <= 20 && hi[0] >= 180 && pixel({ vid }, 2, 2, c0) && c0[3] >= 120 &&
                            (doc->FindLayer(vid)->shapeDensity = 1.0f, doc->Commit(), pixel({ vid }, 25, 100, c1)) && c1[3] > 0;
         fprintf(stderr, "PROBE soft shape bounds: lo %.1f hi %.1f corner a %d x25 a %d\n", lo[0], hi[0], (int)c0[3], (int)c1[3]);
         expect("parity: soft shape bounds cover the fill", cover);
         bool hostile = true;
         const float bad[4][2] = { { NAN, NAN }, { -1.0f, -5.0f }, { 7.0f, 1e9f }, { INFINITY, -INFINITY } };
         for (const auto& b : bad)
         {
            Layer* hl = doc->FindLayer(vid);
            hl->shapeDensity = b[0], hl->shapeFeather = b[1];
            doc->Commit();
            hostile = hostile && pixel({ vid }, 100, 100, p);
         }
         // Saved hostile values load clamped.
         doc->FindLayer(vid)->shapeDensity = 0.5f, doc->FindLayer(vid)->shapeFeather = 4.0f;
         doc->Commit();
         std::string txt = doc->DocText();
         const size_t at = txt.find("vsoft " + std::to_string(vid) + " ");
         if (at != std::string::npos)
            txt.replace(at, txt.find('\n', at) - at, "vsoft " + std::to_string(vid) + " nan 7");
         doc->SetDocText(txt);
         doc->Layers();
         const Layer* ll = doc->FindLayer(vid);
         hostile = hostile && at != std::string::npos && ll != nullptr && ll->shapeFeather == 0.0f && ll->shapeDensity == 1.0f &&
                   pixel({ vid }, 100, 100, p);
         expect("parity: hostile values render", hostile);
         // The frame skips a subtracted margin: 50..150 minus 40..160 x 40..140 leaves 50..150 x 140..150.
         Sh cut = q;
         cut.x0 = 40, cut.y0 = 40, cut.x1 = 160, cut.y1 = 140;
         cut.op = Sh::kSubtract;
         cut.strokeOn = false;
         Layer* fl = doc->FindLayer(vid);
         fl->shapes = { q, cut };
         fl->shapes[0].strokeOn = false;
         fl->shapeDensity = 0.5f, fl->shapeFeather = 4.0f;
         doc->Commit();
         int fr[4] = {};
         const bool frame = doc->SoftShapeFrame(vid, fr) && fr[0] == 50 && fr[1] == 140 && fr[2] == 150 && fr[3] == 150;
         fprintf(stderr, "PROBE soft shape frame: %d %d %d %d\n", fr[0], fr[1], fr[2], fr[3]);
         expect("parity: soft shape frame skips a subtracted margin", frame);
         // The scan is bounded: a 2 px spot in 4000 x 3000 takes at most 4 x 14 strips; empty stops after the top edge.
         const int big[4] = { 0, 0, 4000, 3000 }, spot[4] = { 2500, 1700, 2502, 1702 };
         int calls = 0, got[4] = {};
         const bool found = Scene2DNode::TrimToPainted(big, [&](const int st[4], int pp[4]) {
            calls++;
            pp[0] = std::max(st[0], spot[0]), pp[1] = std::max(st[1], spot[1]), pp[2] = std::min(st[2], spot[2]), pp[3] = std::min(st[3], spot[3]);
         }, got);
         const bool spotOk = found && got[0] == 2500 && got[1] == 1700 && got[2] == 2502 && got[3] == 1702 && calls <= 56;
         int ecalls = 0;
         const bool none = !Scene2DNode::TrimToPainted(big, [&](const int[4], int pp[4]) {
            ecalls++;
            pp[0] = pp[1] = pp[2] = pp[3] = 0;
         }, got);
         const int emptyR[4] = { 0, 0, 0, 0 }, small[4] = { 3, 4, 9, 7 };
         const bool edges = !Scene2DNode::TrimToPainted(emptyR, [](const int st[4], int pp[4]) { std::copy(st, st + 4, pp); }, got) &&
                            Scene2DNode::TrimToPainted(small, [](const int st[4], int pp[4]) { std::copy(st, st + 4, pp); }, got) && got[0] == 3 &&
                            got[1] == 4 && got[2] == 9 && got[3] == 7;
         fprintf(stderr, "PROBE trim to painted: spot %d calls %d empty calls %d edges %d\n", (int)spotOk, calls, ecalls, (int)edges);
         expect("parity: soft shape frame scan is bounded", spotOk && none && ecalls <= 14 && edges);
         doc->RemoveLayer(vid);
         doc->Commit();
      }
      // Arrowhead Concavity (PhotoCraft arrow_concavity_takes_minus_fifty_to_fifty): +50 pulls the triangle's back
      // halfway to its tip, leaving a notch; the tip stays; old out-of-range values load clamped.
      {
         using Sh = Scene2DNode::Shape;
         Layer& vl = doc->AddLayer(Kind::Vector, 0, 0);
         const int vid = vl.id;
         Sh l;
         l.type = Sh::kLine;
         l.x0 = 100, l.y0 = 200, l.x1 = 300, l.y1 = 200;   // head L = 60, back at x 300, tip at 360
         l.fillOn = false;
         l.strokeOn = true;
         l.strokeC[0] = 1.0f;
         l.width = 10.0f;
         l.arrowE = 2;
         l.arrowSize = 6.0f;
         vl.shapes.push_back(l);
         doc->Commit();
         uint8_t a0[4] = {}, a1[4] = {}, a2[4] = {};
         const bool flat = pixel({ vid }, 320, 200, a0) && a0[3] > 200;
         if (Layer* vv = doc->FindLayer(vid))
            vv->shapes[0].arrowConcave = 50.0f;
         doc->Commit();
         expect("arrow: Concavity 50 notches the triangle's back, the tip stays",
                flat && pixel({ vid }, 320, 200, a1) && a1[3] < 4 && pixel({ vid }, 345, 200, a2) && a2[3] > 200);
         doc->RemoveLayer(vid);
         doc->Commit();
      }
      // Arrows under a layer transform (PhotoCraft shape.rs arrow scale tests). Infinite never bakes a transform into
      // the item: the line stays live (ends, width, head) and the picture is the transformed outline, so what a bake
      // would give (the path a non-uniform diagonal scale leaves, the head length an axial or reflected scale gives)
      // is what shows. Each case: the scaled picture sampled back through the layer matrix equals the unscaled one.
      {
         using Sh = Scene2DNode::Shape;
         static int sArrowFrame = 1 << 22;
         auto render = [&](int id, std::vector<uint8_t>& rgba) { return doc->RenderSet({ id }, ++sArrowFrame, rgba) && rgba.size() >= (size_t)W * H * 4; };
         auto alphaAt = [&](const std::vector<uint8_t>& px, float x, float y) {
            const int ix = (int)std::lround(x), iy = (int)std::lround(y);
            return ix < 0 || iy < 0 || ix >= W || iy >= H ? 0 : (int)px[((size_t)iy * W + ix) * 4 + 3];
         };
         struct Case { const char* row; float x0, y0, x1, y1, width; int head; float sx, sy, angle; };
         const Case cases[] = {
            { "parity: headless arrow survives nonuniform diagonal scale", 100, 100, 200, 200, 5, 0, 2, 1, 0 },
            { "parity: headless diagonal arrow preserves geometry after nonuniform scale", 120, 80, 220, 240, 6, 0, 1, 2.5f, 0 },
            { "parity: zero length headless arrow survives scale", 150, 150, 150, 150, 5, 0, 2, 1, 0 },
            { "parity: headless short arrow remains editable after scaling", 150, 150, 150.5f, 150, 0.05f, 0, 0.5f, 0.5f, 0 },
            { "parity: scale above minimum still keeps live arrow editable", 100, 150, 200, 150, 5, 2, 0.5f, 0.5f, 0 },
            { "parity: reflected horizontal arrow uses axial scale for head length", 100, 150, 200, 150, 5, 2, -2, 1, 0 },
            { "parity: anisotropic diagonal arrow cannot remain parametric", 100, 100, 200, 200, 5, 2, 2, 1, 0 },
            { "parity: uniform scale preserves diagonal arrow axes", 100, 100, 160, 160, 5, 2, 2, 2, 0 },
            { "parity: forty five degree rotation retains live arrow and geometry", 100, 150, 220, 150, 6, 2, 1, 1, 45 },
         };
         for (const Case& c : cases)
         {
            Layer& vl = doc->AddLayer(Kind::Vector, 0, 0);
            const int vid = vl.id;
            Sh l;
            l.type = Sh::kLine;
            l.x0 = c.x0, l.y0 = c.y0, l.x1 = c.x1, l.y1 = c.y1;
            l.fillOn = false;
            l.strokeOn = true;
            l.width = c.width;
            l.arrowE = c.head;
            l.arrowSize = 6.0f;
            vl.shapes.push_back(l);
            doc->Commit();
            std::vector<uint8_t> o, s;
            float mo[6], ms[6];
            bool ok = render(vid, o);
            doc->LayerMatrix(*doc->FindLayer(vid), mo);
            Layer* sl = doc->FindLayer(vid);
            sl->sx = c.sx, sl->sy = c.sy, sl->angle = c.angle;
            doc->Commit();
            ok = ok && render(vid, s);
            doc->LayerMatrix(*doc->FindLayer(vid), ms);
            const float det = ms[0] * ms[4] - ms[1] * ms[3];
            int covered = 0, wrong = 0;
            for (int y = 0; ok && y < H; y += 2)
               for (int x = 0; x < W; x += 2)
               {
                  // doc point -> the layer's own px -> where the unscaled layer drew it
                  const float dx = x - ms[2], dy = y - ms[5];
                  const float qx = (ms[4] * dx - ms[1] * dy) / det, qy = (-ms[3] * dx + ms[0] * dy) / det;
                  const int a = alphaAt(s, (float)x, (float)y);
                  const int b = alphaAt(o, mo[0] * qx + mo[1] * qy + mo[2], mo[3] * qx + mo[4] * qy + mo[5]);
                  if (a > 128 || b > 128)
                     covered++;
                  if ((a > 128) != (b > 128) && std::abs(a - b) > 96)
                     wrong++;
               }
            const Layer* after = doc->FindLayer(vid);
            const bool live = after != nullptr && after->shapes.size() == 1 && after->shapes[0].type == Sh::kLine &&
                              after->shapes[0].x1 == c.x1 && after->shapes[0].width == c.width && after->shapes[0].arrowE == c.head;
            const bool empty = c.x0 == c.x1 && c.y0 == c.y1;
            const bool same = ok && (empty || covered == 0 || wrong * 10 <= covered);
            fprintf(stderr, "PROBE arrow scale %.2f,%.2f rot %.0f head %d: covered %d wrong %d live %d\n", c.sx, c.sy, c.angle, c.head, covered,
                    wrong, (int)live);
            expect(c.row, same && live);
            doc->RemoveLayer(vid);
            doc->Commit();
         }
      }
      // Combine Shapes across layers (PhotoCraft combine_shapes_*): two 40x40 rects overlapping 20x20, the lower one
      // moved by its layer transform. Each op merges into the top layer (its name, fill and selection), one undo step
      // brings both back; a paint layer in the selection is left alone; a locked layer refuses without a step.
      {
         using Sh = Scene2DNode::Shape;
         auto rectItem = [](float x0, float y0, float grey) {
            Sh r;
            r.type = Sh::kRect;
            r.x0 = x0, r.y0 = y0, r.x1 = x0 + 40, r.y1 = y0 + 40;
            for (int c = 0; c < 3; c++)
               r.fillC[c] = grey;
            return r;
         };
         auto coverage = [&](int id) {
            std::vector<uint8_t> rgba;
            if (!doc->RenderSet({ id }, ++sParFrame, rgba) || rgba.size() < (size_t)W * H * 4)
               return -1.0f;
            double sum = 0.0;
            for (size_t i = 3; i < (size_t)W * H * 4; i += 4)
               sum += rgba[i] / 255.0;
            return (float)sum;
         };
         auto make = [&](int& a, int& b) {
            Layer& la = doc->AddLayer(Kind::Vector, 0, 0);
            la.shapes.push_back(rectItem(0, 0, 0.0f));
            la.x += 10.0f, la.y += 10.0f;   // the layer moves it: shows at 10..50
            a = la.id;
            Layer& lb = doc->AddLayer(Kind::Vector, 0, a);
            lb.name = "Rectangle 2";
            lb.shapes.push_back(rectItem(30, 30, 0.5f));
            b = lb.id;
            doc->Commit();
         };
         const float want[4] = { 2800, 1200, 400, 2400 };
         const std::vector<int> sel0 = sSel;
         for (int op = 0; op < 4; op++)
         {
            int a = 0, b = 0;
            make(a, b);
            const size_t n0 = doc->Layers().size(), u0 = gUndoStack.size();
            sSel = { a, b };
            CombineShapes(doc, op);
            const Layer* kb = doc->FindLayer(b);
            const float cov = coverage(b);
            const bool ok = doc->FindLayer(a) == nullptr && kb != nullptr && kb->name == "Rectangle 2" && kb->shapes.size() == 2 &&
                            kb->shapes[0].fillC[0] == 0.5f && kb->shapes[1].op == op && sSel == std::vector<int>{ b } &&
                            std::fabs(cov - want[op]) < 2.0f && gUndoStack.size() == u0 + 1;
            printf("    combine op %d covers %.1f px (want %.0f)\n", op, cov, want[op]);
            expect(op == 0 ? "combine shapes: Unite merges into the top layer" : op == 1 ? "combine shapes: Subtract Front Shape"
                   : op == 2 ? "combine shapes: Intersect Shape Areas" : "combine shapes: Exclude Overlapping Shapes", ok);
            if (!undoBack())
               return false;
            expect("combine shapes: one undo brings both layers back", doc->FindLayer(a) != nullptr && doc->Layers().size() == n0);
            doc->RemoveLayer(a);
            doc->RemoveLayer(b);
            doc->Commit();
         }
         {
            int a = 0, b = 0;
            make(a, b);
            const int p = doc->AddPaintLayer();
            sSel = { p, a, b };
            CombineShapes(doc, 0);
            expect("combine shapes: a selected paint layer is left alone", doc->FindLayer(p) != nullptr && doc->FindLayer(a) == nullptr &&
                                                                               std::fabs(coverage(b) - 2800.0f) < 2.0f);
            doc->RemoveLayer(p);
            doc->RemoveLayer(b);
            doc->Commit();
         }
         {
            int a = 0, b = 0;
            make(a, b);
            doc->FindLayer(a)->lock = Scene2DNode::kLockAll;
            const size_t u0 = gUndoStack.size();
            sSel = { a, b };
            CombineShapes(doc, 0);
            const bool lockedOk = doc->FindLayer(a) != nullptr && doc->FindLayer(b)->shapes.size() == 1 && gUndoStack.size() == u0;
            doc->FindLayer(a)->lock = 0;
            sSel = { b };
            const bool single = doc->CombineShapeLayers(sSel, 0) == 0 && doc->FindLayer(a) != nullptr;
            expect("combine shapes: a locked layer refuses with no step; one layer keeps its own ops", lockedOk && single);
            doc->RemoveLayer(a);
            doc->RemoveLayer(b);
            doc->Commit();
         }
         sSel = sel0;
      }
      // Align and Distribute (PhotoCraft layer_multi_cmds/align.rs): three bars 10, 20 and 30 px wide at x 0, 30, 100.
      // Left edges step evenly; Horizontal Spacing evens the gaps (35 px); with a key object the key stays and the
      // others sit the asked spacing away; Align to Key Object lines up on the key without moving it.
      {
         using Sh = Scene2DNode::Shape;
         auto bar = [&](float x0, float w) {
            Layer& l = doc->AddLayer(Kind::Vector, 0, 0);
            Sh r;
            r.type = Sh::kRect;
            r.x0 = x0, r.y0 = 200, r.x1 = x0 + w, r.y1 = 220 + w;
            l.shapes.push_back(r);
            return l.id;
         };
         const int a = bar(0, 10), b = bar(30, 20), c = bar(100, 30);
         doc->Commit();
         auto left = [&](int id) {   // the shapes' left edge, as Align and Distribute measure it
            float lo[2] = { -1, -1 }, hi[2];
            ContentBounds(doc, id, lo, hi);
            return lo[0];
         };
         auto reset = [&]() {
            for (int id : { a, b, c })
               if (Layer* l = doc->FindLayer(id))
                  l->x = doc->Doc().w * 0.5f, l->y = doc->Doc().h * 0.5f;
            doc->Commit();
         };
         const std::vector<int> sel0 = sSel;
         const int to0 = sAlignTo;
         const float gap0 = sDistSpacing;
         const bool hadSel = doc->HasSelection();
         if (hadSel)
            doc->Deselect();
         sAlignTo = 0;
         sSel = { a, b, c };
         Distribute(doc, 0);
         expect("distribute: left edges step evenly, the outer two stay", about(left(a), 0) && about(left(b), 50) && about(left(c), 100));
         reset();
         Distribute(doc, 6);
         expect("distribute: Horizontal Spacing evens the gaps", about(left(a), 0) && about(left(b), 45) && about(left(c), 100));
         reset();
         sAlignTo = 2;
         sDistSpacing = 5.0f;
         sSel = { a, c, b };   // b is the key object (the active layer)
         Distribute(doc, 6);
         expect("distribute: spacing round a key object keeps the key, others 5 px away", about(left(b), 30) && about(left(a), 15) && about(left(c), 55));
         reset();
         sSel = { a, b, c };
         Align(doc, 0);
         expect("align: to a key object, it stays and the others line up on it", about(left(c), 100) && about(left(a), 100) && about(left(b), 100));
         reset();
         sAlignTo = 1;
         Align(doc, 2);
         expect("align: to the canvas, right edges meet the canvas edge", about(left(a), doc->Doc().w - 10.0f) && about(left(c), doc->Doc().w - 30.0f));
         sAlignTo = to0;
         sDistSpacing = gap0;
         sSel = sel0;
         for (int id : { a, b, c })
            doc->RemoveLayer(id);
         doc->Commit();
      }
      // Eyedropper sample box (PhotoCraft sample_zoom_box_tests): at 100 % a 3 by 3 is x-1..x+2, a 5 by 5
      // x-2..x+3; at 50 % a 3 by 3 covers 8 x 8; above 100 % and without a zoom it is the centred square;
      // a point is one pixel at every zoom; a far zoomed out box is capped and clipped.
      {
         int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
         expect("pick box 3 at 100%", Scene2DNode::PickBox(200, 200, 3, 1.0f, 400, 400, x0, y0, x1, y1) &&
                x0 == 199 && x1 == 203 && y0 == 199 && y1 == 203);
         expect("pick box 5 at 100%", Scene2DNode::PickBox(200, 200, 5, 1.0f, 400, 400, x0, y0, x1, y1) &&
                x0 == 198 && x1 == 204);
         expect("pick box 3 at 50% is 8x8", Scene2DNode::PickBox(200, 200, 3, 0.5f, 400, 400, x0, y0, x1, y1) &&
                x1 - x0 == 8 && y1 - y0 == 8 && x0 <= 200 && x1 > 200);
         for (float z : { 2.0f, 3.125f, 128.0f, 0.0f })
            expect("pick box centred above 100%", Scene2DNode::PickBox(200, 200, 3, z, 400, 400, x0, y0, x1, y1) &&
                   x0 == 199 && x1 == 202);
         for (float z : { 0.0f, 0.05f, 0.5f, 1.0f, 4.0f })
            expect("pick point is one pixel", Scene2DNode::PickBox(200, 200, 1, z, 400, 400, x0, y0, x1, y1) &&
                   x0 == 200 && x1 == 201);
         expect("pick box far out is capped", Scene2DNode::PickBox(50000, 50000, 101, 0.01f, 100000, 100000, x0, y0, x1, y1) &&
                x1 - x0 <= Scene2DNode::kPickBoxMax && y1 - y0 <= Scene2DNode::kPickBoxMax);
         expect("pick box clipped at the corner", Scene2DNode::PickBox(0, 0, 101, 0.01f, 400, 400, x0, y0, x1, y1) &&
                x0 == 0 && y0 == 0 && x1 == 400 && y1 == 400);
      }
      // Mesh warp split (PhotoCraft warp_split_default_grid_tests and warp_remove_split_default_grid_tests): the
      // 400 x 300 box at 200,150. The Default grid's one-way split keeps the thirds across its line only.
      {
         using WG = Scene2DNode::WarpGrid;
         const float box[8] = { 200, 150, 600, 150, 600, 450, 200, 450 };
         auto fresh = [&](WG& m, WG& r) { m = WG(); Scene2DNode::WarpGridRest(m, box); r = m; };
         auto cols = [](const WG& g) { std::vector<float> v; for (int i = 0; i < g.Nx(); i++) v.push_back(g.pts[i * 2]); return v; };
         auto rows = [](const WG& g) { std::vector<float> v; for (int j = 0; j < g.Ny(); j++) v.push_back(g.pts[(size_t)j * g.Nx() * 2 + 1]); return v; };
         auto nearVec = [](const std::vector<float>& got, std::vector<float> want) {
            if (got.size() != want.size())
               return false;
            for (size_t i = 0; i < got.size(); i++)
               if (std::fabs(got[i] - want[i]) > 0.05f)
                  return false;
            return true;
         };
         auto split = [&](WG& m, WG& r, float x, float y, int how) {
            float st[2] = { 0, 0 };
            return Scene2DNode::WarpGridParam(m, x, y, st[0], st[1]) && Scene2DNode::SplitWarpGrid(m, r, st[0], st[1], how);
         };
         const std::vector<float> tx = { 200.0f, 200.0f + 400.0f / 3.0f, 200.0f + 800.0f / 3.0f, 600.0f };
         const std::vector<float> ty = { 150, 250, 350, 450 };
         WG m, r;
         fresh(m, r);
         expect("warp split H of the Default grid", split(m, r, 400, 320, Scene2DNode::kWarpSplitH) &&
                nearVec(cols(m), tx) && nearVec(rows(m), { 150, 320, 450 }) && nearVec(rows(r), { 150, 320, 450 }));
         expect("warp split of a split grid adds only its line", split(m, r, 300, 200, Scene2DNode::kWarpSplitV) &&
                nearVec(cols(m), { tx[0], 300, tx[1], tx[2], tx[3] }) && nearVec(rows(m), { 150, 320, 450 }));
         fresh(m, r);
         expect("warp split V of the Default grid", split(m, r, 300, 200, Scene2DNode::kWarpSplitV) &&
                nearVec(cols(m), { 200, 300, 600 }) && nearVec(rows(m), ty));
         expect("removing the only V split gives the Default grid back", split(m, r, 300, 300, Scene2DNode::kWarpSplitRemove) &&
                nearVec(cols(m), tx) && nearVec(rows(m), ty) && m.deflt);
         fresh(m, r);
         expect("warp split crosswise keeps both thirds", split(m, r, 300, 320, Scene2DNode::kWarpSplitCross) &&
                nearVec(cols(m), { tx[0], 300, tx[1], tx[2], tx[3] }) && nearVec(rows(m), { 150, 250, 320, 350, 450 }));
         fresh(m, r);
         split(m, r, 400, 320, Scene2DNode::kWarpSplitH);
         expect("removing the only H split gives the Default grid back", split(m, r, 400, 330, Scene2DNode::kWarpSplitRemove) &&
                m.Nx() == 4 && m.Ny() == 4 && nearVec(rows(m), ty) && m.deflt);
         // A 4 x 4 grid that is not the Default one: a horizontal split keeps every section.
         fresh(m, r);
         m.deflt = r.deflt = false;
         expect("warp split H of another grid keeps its rows", split(m, r, 400, 320, Scene2DNode::kWarpSplitH) &&
                nearVec(rows(m), { 150, 250, 320, 350, 450 }));
         // A moved point on a row third is kept by the split (nothing is lost); the plain third goes.
         fresh(m, r);
         m.pts[(1 * 4 + 1) * 2 + 1] += 20.0f;
         expect("an edited third survives the split", split(m, r, 400, 400, Scene2DNode::kWarpSplitH) && m.Ny() == 4 &&
                std::fabs(m.pts[(1 * 4 + 1) * 2 + 1] - 270.0f) < 0.05f);
         // A new line lies on the bilinear pieces either side, so the picture does not change.
         fresh(m, r);
         m.pts[(0 * 4 + 3) * 2] += 60.0f;   // top right corner pulled right
         m.deflt = r.deflt = false;
         Scene2DNode::SplitWarpGrid(m, r, 5.0f / 6.0f, 0.5f, Scene2DNode::kWarpSplitV);   // the middle of the last column
         expect("a split line keeps the picture", m.Nx() == 5 && std::fabs(m.pts[3 * 2] - (tx[2] + 660.0f) * 0.5f) < 0.05f &&
                std::fabs(r.pts[3 * 2] - (tx[2] + tx[3]) * 0.5f) < 0.05f);
         // The whole Default grid bent before a split: removing the split gives the bent grid back as it was.
         {
            fresh(m, r);
            m.pts[1 * 2 + 1] -= 40.0f;
            m.pts[(4 + 2) * 2] += 25.0f;
            const WG bent = m;
            const bool did = split(m, r, 400, 320, Scene2DNode::kWarpSplitH);
            float st[2] = { 0.5f, 0.0f };
            for (size_t j = 0; j < m.vs.size(); j++)
               if (std::fabs(m.vs[j] - (320.0f - 150.0f) / 300.0f) < 0.02f)
                  st[1] = m.vs[j];
            const bool back = did && Scene2DNode::SplitWarpGrid(m, r, st[0], st[1], Scene2DNode::kWarpSplitRemove);
            bool same = back && m.Nx() == bent.Nx() && m.Ny() == bent.Ny() && m.pts.size() == bent.pts.size();
            for (size_t i = 0; same && i < m.pts.size(); i++)
            {
               same = std::fabs(m.pts[i] - bent.pts[i]) < 0.05f;
               if (!same)
                  fprintf(stderr, "PROBE bent default grid: pt %zu got %.2f want %.2f\n", i, m.pts[i], bent.pts[i]);
            }
            fprintf(stderr, "PROBE bent default grid: split %d removed %d same %d (%dx%d)\n", (int)did, (int)back, (int)same, m.Nx(), m.Ny());
            expect("parity: a bent default grid comes back bent", same);
         }
         // The grid stops at kWarpLinesMax lines a side.
         fresh(m, r);
         for (int k = 1; k < 40; k++)
            split(m, r, 200 + k * 10.0f, 300, Scene2DNode::kWarpSplitV);
         expect("warp grid lines are capped", m.Nx() == Scene2DNode::kWarpLinesMax && r.Nx() == m.Nx());
      }
      // Mesh warp with a pixel mask and a selection (PhotoCraft linked_mask_with_a_selection_warps_only_the_selected_
      // region): the selected box moves 50 px down with its mask; where it left reads clear and revealed; the
      // unselected part of the mask stays with the unselected pixels.
      {
         using WG = Scene2DNode::WarpGrid;
         const float red[3] = { 1.0f, 0.0f, 0.0f };
         const int id = doc->AddPaintLayer();
         doc->SelectRect(10, 10, 40, 30, Scene2DNode::kSelNew, 0.0f, false);
         doc->FillPixels(id, red, 1.0f);
         doc->SelectRect(10, 10, 20, 30, Scene2DNode::kSelNew, 0.0f, false);   // hidden, selected
         doc->SelectRect(30, 10, 40, 30, Scene2DNode::kSelAdd, 0.0f, false);   // hidden, not selected
         const bool masked = doc->MaskHideSelection(id);
         doc->SelectRect(10, 10, 30, 30, Scene2DNode::kSelNew, 0.0f, false);
         doc->Commit();
         const Layer* l = doc->FindLayer(id);
         const std::vector<std::string> from = l->tiles, mfrom = l->mtiles;
         const float c[8] = { 10, 10, 30, 10, 30, 30, 10, 30 };
         WG rest;
         Scene2DNode::WarpGridRest(rest, c);
         WG mv = rest;
         for (int k = 0; k < mv.Count(); k++)
            mv.pts[k * 2 + 1] += 50.0f;
         const bool warped = doc->MeshWarp(id, from, mv, true, false, &rest, &mfrom);
         std::vector<uint8_t> px, mk;
         int pw = 0, ph = 0;
         doc->ReadPaint(id, px, pw, ph);
         const bool hasMask = doc->MaskInDoc(id, mk);
         auto alphaAt = [&](int x, int y) { return pw > x && ph > y ? (int)px[((size_t)(ph - 1 - y) * pw + x) * 4 + 3] : -1; };
         auto maskAt = [&](int x, int y) { return hasMask ? (int)mk[(size_t)(doc->Doc().h - 1 - y) * (size_t)doc->Doc().w + x] : -1; };
         fprintf(stderr, "PROBE warp mask: masked %d warped %d moved a %d m %d/%d vacated a %d m %d still a %d m %d copied m %d\n",
                 (int)masked, (int)warped, alphaAt(25, 65), maskAt(15, 65), maskAt(25, 65), alphaAt(15, 15), maskAt(15, 15),
                 alphaAt(35, 15), maskAt(35, 15), maskAt(35, 65));
         expect("parity: a linked mask with a selection warps only the selected region",
                masked && warped && alphaAt(25, 65) > 250 && maskAt(15, 65) < 5 && maskAt(25, 65) > 250 && alphaAt(15, 15) < 5 &&
                maskAt(15, 15) > 250 && alphaAt(35, 15) > 250 && maskAt(35, 15) < 5 && maskAt(35, 65) > 250);
         doc->RemoveLayer(id);
         doc->Deselect();
         doc->Commit();
      }
      // A mesh warp shrinking a 1 px checkerboard 4x reads its even grey, not aliased black and white (PhotoCraft
      // a_shrinking_mesh_warp_is_prefiltered).
      {
         using WG = Scene2DNode::WarpGrid;
         const int DW = doc->Doc().w, DH = doc->Doc().h;
         const int id = doc->AddPaintLayer();
         const float blk[3] = { 0.0f, 0.0f, 0.0f }, wht[3] = { 1.0f, 1.0f, 1.0f };
         doc->SelectRect(10, 10, 170, 170, Scene2DNode::kSelNew, 0.0f, false);
         doc->FillPixels(id, blk, 1.0f);
         std::vector<uint8_t> region((size_t)DW * DH, 0);
         for (int y = 10; y < 170 && y < DH; y++)
            for (int x = 10; x < 170 && x < DW; x++)
               region[(size_t)(DH - 1 - y) * DW + x] = (x + y) % 2 == 0 ? 255 : 0;   // selection rows are bottom first
         doc->CombineSelection(region, Scene2DNode::kSelNew);
         const float s60 = doc->SelectionAt(60, 60), s61 = doc->SelectionAt(61, 60);
         const bool filled = doc->FillPixels(id, wht, 1.0f);
         fprintf(stderr, "PROBE mesh prefilter fill: sel(60,60) %.2f sel(61,60) %.2f filled %d\n", s60, s61, (int)filled);
         doc->Deselect();
         doc->Commit();
         const std::vector<std::string> from = doc->FindLayer(id)->tiles;
         const float c[8] = { 10, 10, 170, 10, 170, 170, 10, 170 };
         WG rest;
         Scene2DNode::WarpGridRest(rest, c);
         WG mv = rest;
         for (int k = 0; k < mv.Count(); k++)
         {
            mv.pts[k * 2] = 10.0f + (mv.pts[k * 2] - 10.0f) * 0.25f;
            mv.pts[k * 2 + 1] = 10.0f + (mv.pts[k * 2 + 1] - 10.0f) * 0.25f;
         }
         std::vector<uint8_t> px;
         int pw = 0, ph = 0;
         if (doc->ReadPaint(id, px, pw, ph) && pw > 100 && ph > 100)
         {
            const uint8_t* a = &px[((size_t)(ph - 1 - 60) * pw + 60) * 4];
            const uint8_t* b = &px[((size_t)(ph - 1 - 60) * pw + 61) * 4];
            fprintf(stderr, "PROBE mesh prefilter before: %dx%d (60,60) %d %d %d %d (61,60) %d %d %d %d\n", pw, ph, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
         }
         const bool warped = doc->MeshWarp(id, from, mv, true, false, &rest);
         doc->ReadPaint(id, px, pw, ph);
         int lo = 255, hi = 0;
         for (int y = 18; y < 42 && y < ph; y++)
            for (int x = 18; x < 42 && x < pw; x++)
            {
               const int v = px[((size_t)(ph - 1 - y) * pw + x) * 4];
               lo = std::min(lo, v);
               hi = std::max(hi, v);
            }
         if (!warped || hi - lo >= 60 || lo < 70 || hi > 185)
            fprintf(stderr, "PROBE mesh prefilter: warped %d lo %d hi %d alpha(30,30) %d rest %d pts %zu\n", (int)warped, lo, hi,
                    pw > 30 && ph > 30 ? (int)px[((size_t)(ph - 1 - 30) * pw + 30) * 4 + 3] : -1, rest.Count(), rest.pts.size());
         expect("parity: a shrinking mesh warp is prefiltered", warped && hi >= lo && hi - lo < 60 && lo >= 70 && hi <= 185);
         doc->RemoveLayer(id);
         doc->Commit();
      }
      // Link Layers (PhotoCraft layer_multi_cmds tests): group ids, toggles, Select Linked, linked moves, duplicates.
      {
         doc->Deselect();
         doc->Commit();
         std::vector<uint8_t> px4((size_t)16 * 4, 255);
         auto mk = [&](int x, int y) { return doc->AddFileLayer(0, "Link", x, y, 4, 4, px4); };
         auto grp = [&](int id) { const Layer* l = doc->FindLayer(id); return l != nullptr ? l->link : (uint64_t)0; };
         // A file layer stores its centre: the 4 x 4 test layers' corners are 2 px up-left of it.
         auto at = [&](int id) { const Layer* l = doc->FindLayer(id); return l != nullptr ? ImVec2(l->x - 2.0f, l->y - 2.0f) : ImVec2(-1.0f, -1.0f); };
         auto same = [](ImVec2 a, float x, float y) { return std::fabs(a.x - x) < 0.01f && std::fabs(a.y - y) < 0.01f; };
         auto stored = [&](std::vector<uint64_t> g) {
            std::vector<int> ids;
            for (uint64_t k : g)
            {
               ids.push_back(mk(0, 0));
               doc->FindLayer(ids.back())->link = k;
            }
            return ids;
         };
         auto members = [&](uint64_t g) { int n = 0; for (const Layer& l : doc->Layers()) n += g != 0 && l.link == g ? 1 : 0; return n; };
         // Link the given layers as a fresh group: one history step, every one in it and nobody else.
         auto fresh = [&](std::vector<int> ids, bool& ok) {
            sSel = ids;
            const size_t u0 = gUndoStack.size();
            const bool linked = LinkSelected(doc, -1);
            const uint64_t g = grp(ids[0]);
            bool all = g != 0;
            for (int id : ids) all = all && grp(id) == g;
            ok = ok && linked && all && gUndoStack.size() == u0 + 1 && members(g) == (int)ids.size();
            return g;
         };
         auto clear = [&](std::vector<int> ids) { for (int id : ids) doc->RemoveLayer(id, false); doc->Commit(); };
         const uint64_t kTop = UINT64_MAX;
         {
            bool ok = true;
            std::vector<int> ids = stored({ 0, 0, 0, 0 });
            const uint64_t g1 = fresh({ ids[0], ids[1] }, ok), g2 = fresh({ ids[2], ids[3] }, ok);
            sSel = { ids[2], ids[3] };
            const bool off = !LinkSelected(doc, -1);
            fprintf(stderr, "PROBE link groups: g1 %llu g2 %llu off %d\n", (unsigned long long)g1, (unsigned long long)g2, (int)off);
            expect("parity: link layers assigns working groups",
                   ok && g1 == 1 && g2 == 2 && off && grp(ids[2]) == 0 && grp(ids[3]) == 0 && grp(ids[0]) == 1 && grp(ids[1]) == 1);
            clear(ids);
         }
         {
            bool ok = true;
            std::vector<int> ids = stored({ kTop, 0 });
            const uint64_t g = fresh(ids, ok);
            sSel = ids;
            const bool off = !LinkSelected(doc, -1) && grp(ids[0]) == 0 && grp(ids[1]) == 0;
            const uint64_t again = fresh(ids, ok);
            clear(ids);
            ids = stored({ kTop, kTop, 0, 0 });
            const uint64_t h = fresh({ ids[2], ids[3] }, ok);
            expect("parity: link layers beside a maximal stored group",
                   ok && g != kTop && off && again == 1 && h != kTop && grp(ids[0]) == kTop && grp(ids[1]) == kTop);
            clear(ids);
         }
         {
            bool ok = true;
            std::vector<int> ids = stored({ kTop - 1, kTop - 1, 0, 0, 0, 0 });
            const uint64_t g = fresh({ ids[2], ids[3] }, ok), h = fresh({ ids[4], ids[5] }, ok);
            expect("parity: link layers near the maximum", ok && g == kTop && h != kTop && h != kTop - 1);
            clear(ids);
         }
         {
            bool ok = true;
            std::vector<int> ids = stored({ 0, 0, kTop, kTop });
            const uint64_t g = fresh({ ids[0], ids[1] }, ok);
            expect("parity: link layers never reuses a group when the largest id is u64 max",
                   ok && g == 1 && grp(ids[2]) == kTop && grp(ids[3]) == kTop);
            clear(ids);
         }
         {
            // 0 is "not linked" here, so the stored top groups are the five highest and the two lowest ids.
            const uint64_t top[] = { kTop, kTop - 1, kTop - 2, 1, 2 };
            std::vector<uint64_t> st;
            for (uint64_t t : top) { st.push_back(t); st.push_back(t); }
            for (int k = 0; k < 4; k++) st.push_back(0);
            bool ok = true;
            std::vector<int> ids = stored(st);
            const size_t n = st.size() - 4;
            const uint64_t g = fresh({ ids[n], ids[n + 1] }, ok), h = fresh({ ids[n + 2], ids[n + 3] }, ok);
            bool kept = true, clash = false;
            for (size_t i = 0; i < 5; i++)
            {
               kept = kept && grp(ids[2 * i]) == top[i] && grp(ids[2 * i + 1]) == top[i];
               clash = clash || g == top[i] || h == top[i];
            }
            const std::vector<int> with = doc->LinkedWith({ ids[n] });
            expect("parity: link layers when every group is huge",
                   ok && !clash && g != h && kept && with.size() == 2 && with[0] == ids[n] && with[1] == ids[n + 1]);
            clear(ids);
         }
         {
            bool ok = true;
            std::vector<int> ids = stored({ kTop, kTop, 0 });
            sSel = { ids[0], ids[1] };
            const bool off = !LinkSelected(doc, -1) && grp(ids[0]) == 0 && grp(ids[1]) == 0;
            Undo();
            doc = FindDoc();
            if (doc == nullptr)
               return false;
            const bool back = grp(ids[0]) == kTop && grp(ids[1]) == kTop;
            fresh(ids, ok);
            expect("parity: unlink a maximal stored group", off && back && ok);
            clear(ids);
         }
         {
            // Explicit Link on a linked pair and Unlink on unlinked layers are no edit at all.
            const int a = mk(0, 0), b = mk(20, 20), c = mk(50, 50);
            doc->Commit();
            sSel = { a };
            const bool noneAlone = doc->LinkedWith(sSel).empty() && !SelectLinked(doc);
            sSel = { a, b };
            const bool on = LinkSelected(doc, -1);
            const size_t u0 = gUndoStack.size();
            const bool repeat = LinkSelected(doc, 1) && gUndoStack.size() == u0;
            sSel = { c };
            const bool unlinkNone = !LinkSelected(doc, 0) && gUndoStack.size() == u0;
            SelectOnly(a);
            Nudge(doc, 5.0f, 3.0f);
            const bool moved = same(at(a), 5, 3) && same(at(b), 25, 23) && same(at(c), 50, 50);
            Undo();
            doc = FindDoc();
            if (doc == nullptr)
               return false;
            const bool undone = same(at(a), 0, 0) && same(at(b), 20, 20);
            SelectOnly(a);
            const bool picked = SelectLinked(doc) && sSel.size() == 2 && Selected(a) && Selected(b) && sSel.back() == a;
            sSel = { a, b, c };
            Nudge(doc, -1.0f, 0.0f);
            const bool all = same(at(c), 49, 50) && same(at(a), -1, 0) && same(at(b), 19, 20);
            sSel = { a, b };
            const bool toggledOff = !LinkSelected(doc, -1) && grp(a) == 0 && grp(b) == 0;
            fprintf(stderr, "PROBE linked move: on %d repeat %d none %d moved %d undone %d picked %d all %d off %d\n", (int)on, (int)repeat,
                    (int)unlinkNone, (int)moved, (int)undone, (int)picked, (int)all, (int)toggledOff);
            expect("parity: linked layers move together and undo",
                   noneAlone && on && repeat && unlinkNone && moved && undone && picked && all && toggledOff);
            expect("parity: select linked layers requires a linked selection", noneAlone);
            clear({ a, b, c });
         }
         {
            const int a = mk(0, 0), b = mk(20, 20), other = mk(50, 50);
            doc->Commit();
            sSel = { a, b };
            LinkSelected(doc, -1);
            sSel = { a, other };
            const size_t u0 = gUndoStack.size();
            const bool sel = SelectLinked(doc) && sSel == std::vector<int>({ a, b }) && Active(doc) != nullptr && Active(doc)->id == b &&
                             gUndoStack.size() == u0;
            bool keeps = true;
            for (int act : { a, b })
               for (int k = 0; k < 2; k++)
               {
                  if (k == 0)
                     SelectOnly(act);
                  keeps = keeps && SelectLinked(doc) && sSel.size() == 2 && Active(doc) != nullptr && Active(doc)->id == act &&
                          gUndoStack.size() == u0;
               }
            expect("parity: select linked layers excludes an unlinked active layer", sel && doc->FindLayer(other) != nullptr);
            expect("parity: select linked layers preserves a linked active layer", keeps);
            clear({ a, b, other });
         }
         {
            // Duplicates: a lone copy joins its original's group; copies of a linked pair get a group of their own and
            // move only each other; a lone copy beside an unlinked layer has nothing to stay linked to.
            const int a = mk(0, 0), b = mk(20, 20), c = mk(50, 50);
            doc->Commit();
            sSel = { a, b };
            LinkSelected(doc, -1);
            const uint64_t g = grp(a);
            SelectOnly(a);
            sPending.what = Pending::Duplicate;
            RunPending(doc);
            const int lone = sSel.empty() ? 0 : sSel.back();
            const bool joins = lone != a && lone != 0 && grp(lone) == g && members(g) == 3;
            doc->RemoveLayer(lone, false);
            sSel = { a, b };
            sPending.what = Pending::Duplicate;
            RunPending(doc);
            const std::vector<int> pair = sSel;
            const uint64_t f = pair.size() == 2 ? grp(pair[0]) : 0;
            const bool own = pair.size() == 2 && f != 0 && f != g && grp(pair[1]) == f && grp(a) == g && grp(b) == g;
            bool partner = false;
            if (own)
            {
               SelectOnly(pair[0]);
               Nudge(doc, 3.0f, 0.0f);
               partner = same(at(pair[1]), 23, 20) && same(at(a), 0, 0) && same(at(b), 20, 20);
            }
            for (int id : pair)
               doc->RemoveLayer(id, false);
            sSel = { a, c };
            sPending.what = Pending::Duplicate;
            RunPending(doc);
            const std::vector<int> two = sSel;
            const bool apart = two.size() == 2 && grp(two[0]) == 0 && grp(two[1]) == 0 && grp(a) == g && grp(b) == g && grp(c) == 0;
            for (int id : two)
               doc->RemoveLayer(id, false);
            // Layer via Copy of one linked layer (a pixel selection on a paint layer) and an Alt-drop copy go the
            // same way as a lone duplicate.
            const int pa = doc->AddPaintLayer();
            const int pb = doc->AddPaintLayer();
            const float white[3] = { 1.0f, 1.0f, 1.0f };
            doc->SelectRect(0, 0, 10, 10, Scene2DNode::kSelNew, 0.0f, false);
            doc->FillPixels(pa, white, 1.0f);
            sSel = { pa, pb };
            LinkSelected(doc, -1);
            const uint64_t pg = grp(pa);
            SelectOnly(pa);
            const size_t n0 = doc->Layers().size();
            const int via = SelectionToLayer(doc, false);
            const bool viaOk = via != 0 && doc->Layers().size() == n0 + 1 && grp(via) == pg && grp(pa) == pg && grp(pb) == pg;
            doc->Deselect();
            fprintf(stderr, "PROBE link duplicates: joins %d own %d partner %d apart %d via %d\n", (int)joins, (int)own, (int)partner,
                    (int)apart, (int)viaOk);
            expect("parity: duplicating one linked layer keeps the copy in its link group", joins && apart);
            expect("parity: duplicating a linked pair links the copies to each other", own && partner);
            expect("parity: layer via copy of one linked layer keeps the copy in its link group", viaOk);
            expect("parity: copy dragging linked layers relinks the copies", joins && own);
            clear({ a, b, c, pa, pb, via });
         }
      }
      // Crop at an angle (PhotoCraft crop_at_90_degrees_is_rotate_then_crop_in_one_step, crop_at_a_small_angle_*):
      // the layers turn by minus the box's turn about its centre and the document takes the box's size, one step.
      {
         Layer& l = doc->AddLayer(Kind::Vector, 0, 0);
         Scene2DNode::Shape r;
         r.type = Scene2DNode::Shape::kRect;
         r.x0 = 0, r.y0 = 0, r.x1 = 40, r.y1 = 20;
         l.shapes.push_back(r);
         const int id = l.id;
         doc->Commit();
         auto centre = [&](int lid, float& cx, float& cy) {
            const Layer* q = doc->FindLayer(lid);
            float bw = 1, bh = 1, m[6];
            if (q == nullptr || !doc->LayerBox(*q, bw, bh))
               return false;
            doc->LayerMatrix(*q, m);
            cx = m[0] * bw * 0.5f + m[1] * bh * 0.5f + m[2];
            cy = m[3] * bw * 0.5f + m[4] * bh * 0.5f + m[5];
            return true;
         };
         float c0[2] = { 0, 0 };
         centre(id, c0[0], c0[1]);
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Crop document");
         doc->CropRotated(W * 0.5f, H * 0.5f, (float)H, (float)W, 90.0f);
         float c1[2] = { 0, 0 };
         const Layer* t = doc->FindLayer(id);
         expect("crop at 90 turns the document", doc->Doc().w == H && doc->Doc().h == W);
         expect("crop at 90 turns the layer back", t != nullptr && std::fabs(std::remainder(t->angle + 90.0f, 360.0f)) < 0.01f);
         expect("crop at 90 keeps the layer about the centre", centre(id, c1[0], c1[1]) &&
                about(c1[0], H * 0.5f + (c0[1] - H * 0.5f)) && about(c1[1], W * 0.5f - (c0[0] - W * 0.5f)));
         expect("crop at an angle is one undo step", undoBack() && gUndoStack.size() == undo0 && doc->Doc().w == W && doc->Doc().h == H);
         PushUndoCheckpoint("Crop document");
         doc->CropRotated(W * 0.5f, H * 0.5f, (float)W, (float)H, 3.0f);
         expect("crop at a small angle keeps the frame size", doc->Doc().w == W && doc->Doc().h == H);
         undoBack();
         // Trim on the top-left colour: a white ground with a red square in it trims to the square; one undo step.
         {
            const float white[3] = { 1, 1, 1 }, red[3] = { 1, 0, 0 };
            const int g = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(g, white, 1.0f);
            doc->SelectRect(40, 30, 80, 70, Scene2DNode::kSelNew, 0, false);
            doc->FillPixels(g, red, 1.0f);
            doc->Deselect();
            doc->Commit();
            const size_t u0 = gUndoStack.size();
            const bool cut = TrimByCornerColour(doc, false);
            const int tw = doc->Doc().w, th = doc->Doc().h;
            if (!(cut && tw == 40 && th == 40))
               fprintf(stderr, "PROBE trim colour: cut %d -> %d x %d\n", (int)cut, tw, th);
            expect("parity: trim on the top-left colour cuts the edges of that colour", cut && tw == 40 && th == 40);
            expect("parity: trim on the top-left colour is one undo step", undoBack() && gUndoStack.size() == u0 && doc->Doc().w == W && doc->Doc().h == H);
            doc->SelectAll();
            doc->FillPixels(g, white, 1.0f);
            doc->Deselect();
            doc->Commit();
            expect("parity: trim on one colour everywhere leaves the picture alone", !TrimByCornerColour(doc, true) && doc->Doc().w == W);
            doc->RemoveLayer(g);
            doc->Commit();
         }
         sCropAngle = 0.0f;
         expect("straighten levels a line", std::fabs(StraightenAngle(0, 0, 100, 10) - 5.71f) < 0.05f &&
                std::fabs(StraightenAngle(0, 0, -10, 100) - std::remainder(95.71f, 90.0f)) < 0.05f);
         if (doc->FindLayer(id) != nullptr)
         {
            doc->RemoveLayer(id);
            doc->Commit();
         }
      }
      // Perspective Crop size (PhotoCraft perspective_crop_size_tests, an 800 x 500 image): a skewed quad shows
      // a 731 x 588 rectangle, one past the canvas falls back to its longest edges, a rectangle is its own size,
      // and one given side keeps the mean-edge proportions.
      {
         const float skew[8] = { 100, 50, 700, 80, 760, 450, 40, 420 };
         const float past[8] = { 100, 50, 872, 50, 872, 550, 100, 450 };
         const float rect[8] = { 100, 50, 700, 50, 700, 450, 100, 450 };
         const float cross[8] = { 100, 50, 700, 450, 700, 50, 100, 450 };
         int w = 0, h = 0;
         expect("perspective crop: skewed quad free size", Scene2DNode::PerspectiveCropSize(skew, 400, 250, 0, 0, w, h) &&
                std::abs(w - 731) <= 1 && std::abs(h - 588) <= 1);
         expect("perspective crop: quad past the canvas", Scene2DNode::PerspectiveCropSize(past, 400, 250, 0, 0, w, h) && w == 778 && h == 500);
         expect("perspective crop: a rectangle keeps its size", Scene2DNode::PerspectiveCropSize(rect, 400, 250, 0, 0, w, h) && w == 600 && h == 400);
         expect("perspective crop: width alone", Scene2DNode::PerspectiveCropSize(skew, 400, 250, 661, 0, w, h) && w == 661 && h == 375);
         expect("perspective crop: height alone", Scene2DNode::PerspectiveCropSize(skew, 400, 250, 0, 375, w, h) && w == 661 && h == 375);
         expect("perspective crop: a crossed quad is refused", !Scene2DNode::PerspectiveCropSize(cross, 400, 250, 0, 0, w, h));
         // A click or two off a rectangle keeps it near its edges, and one pixel of click error near the parallel-sides
         // limit cannot swing the proportions: both sides of it keep the longest edges (PhotoCraft size tests).
         {
            bool near = true;
            for (float e : { 0.25f, 0.5f, 1.0f, 2.0f })
            {
               const float qa[8] = { 100, 50, 700 + e, 50, 700, 450 + e, 100 - e, 450 };
               const float qb[8] = { 100, 50, 700 + e, 50 + e, 700, 450 + e, 100 - e, 450 };
               for (const float* q : { qa, qb })
               {
                  const bool ok = Scene2DNode::PerspectiveCropSize(q, 400, 250, 0, 0, w, h) && std::fabs(w - 600.0f) <= 2 * e + 1 &&
                                  std::fabs(h - 400.0f) <= 2 * e + 1;
                  if (!ok)
                     fprintf(stderr, "PROBE persp near: e %.2f -> %d x %d\n", e, w, h);
                  near = near && ok;
               }
            }
            expect("parity: a nearly rectangular quad stays near its edges", near);
            bool steady = true;
            for (float x : { 697.0f, 698.0f })
            {
               const float q[8] = { 100, 50, 700, 50, x, 384, 100, 450 };
               const double lw = std::max(600.0, std::hypot(x - 100.0, 384.0 - 450.0));
               const double lh = std::max(400.0, std::hypot(x - 700.0, 384.0 - 50.0));
               const bool ok = Scene2DNode::PerspectiveCropSize(q, 400, 250, 0, 0, w, h) && w == (int)std::lround(lw) && h == (int)std::lround(lh);
               if (!ok)
                  fprintf(stderr, "PROBE persp swing: x %.0f -> %d x %d want %.1f x %.1f\n", x, w, h, lw, lh);
               steady = steady && ok;
            }
            expect("parity: a pixel of click error cannot swing the proportions", steady);
         }
         // A layer covering the document: the quad's corners land on the new document's corners.
         Layer& l = doc->AddLayer(Kind::Vector, 0, 0);
         Scene2DNode::Shape r;
         r.type = Scene2DNode::Shape::kRect;
         r.x0 = 0, r.y0 = 0, r.x1 = (float)W, r.y1 = (float)H;
         l.shapes.push_back(r);
         const int id = l.id;
         doc->Commit();
         const float q[8] = { W * 0.1f, H * 0.1f, W * 0.9f, H * 0.15f, W * 0.95f, H * 0.9f, W * 0.05f, H * 0.85f };
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Crop document");
         const bool ok = doc->PerspectiveCrop(q, 300, 200);
         const Layer* t = doc->FindLayer(id);
         float hg[9] = {};
         bool lands = ok && t != nullptr && t->warpOn && doc->LayerHomography(*t, hg);
         if (lands)
         {
            float m[6];
            doc->LayerMatrix(*t, m);
            // Each quad corner's box point (the plain matrix's inverse) now lands on a corner of the new document.
            const float want[4][2] = { { 0, 0 }, { 300, 0 }, { 300, 200 }, { 0, 200 } };
            for (int k = 0; k < 4 && lands; k++)
            {
               const float det = m[0] * m[4] - m[1] * m[3];
               const float dx = q[k * 2] - m[2], dy = q[k * 2 + 1] - m[5];
               const float bx = (m[4] * dx - m[1] * dy) / det, by = (m[0] * dy - m[3] * dx) / det;
               const float z = hg[6] * bx + hg[7] * by + hg[8];
               const float ox = (hg[0] * bx + hg[1] * by + hg[2]) / z, oy = (hg[3] * bx + hg[4] * by + hg[5]) / z;
               lands = about(ox, want[k][0]) && about(oy, want[k][1]);
            }
         }
         expect("perspective crop: the quad becomes the document", ok && doc->Doc().w == 300 && doc->Doc().h == 200 && lands);
         expect("perspective crop is one undo step", undoBack() && gUndoStack.size() == undo0 && doc->Doc().w == W && doc->Doc().h == H);
         if (doc->FindLayer(id) != nullptr)
         {
            doc->RemoveLayer(id);
            doc->Commit();
         }
         // PhotoCraft #7557: a quad low on a strongly converging picture (its horizon crosses the canvas) is cropped,
         // the layer reaching past the horizon resampled through it, not refused.
         {
            std::vector<uint8_t> red((size_t)W * H * 4);
            for (size_t i = 0; i < red.size(); i += 4)
            {
               red[i] = 255;
               red[i + 1] = red[i + 2] = 0;
               red[i + 3] = 255;
            }
            const int rid = doc->AddFileLayer(0, "red", 0, 0, W, H, red);
            doc->Commit();
            const float kx = W / 100.0f, ky = H / 100.0f;
            const float low[8] = { 40 * kx, 70 * ky, 60 * kx, 70 * ky, 90 * kx, 95 * ky, 10 * kx, 95 * ky };
            const size_t u0 = gUndoStack.size();
            PushUndoCheckpoint("Crop document");
            const bool cropped = doc->PerspectiveCrop(low, 50, 39);
            bool kept = false;
            if (cropped)
               for (const Layer& t : doc->Layers())
               {
                  std::vector<uint8_t> px;
                  if (t.name == "red" && t.kind == Kind::Paint && doc->RenderLayerAlone(t.id, 0, px) && px.size() == (size_t)50 * 39 * 4)
                  {
                     const uint8_t* c = &px[((size_t)20 * 50 + 25) * 4];
                     kept = c[0] == 255 && c[1] == 0 && c[2] == 0 && c[3] == 255;
                     if (!kept)
                        fprintf(stderr, "PROBE persp horizon: (25,20) %d %d %d %d\n", c[0], c[1], c[2], c[3]);
                  }
               }
            expect("parity: a quad below a horizon across the canvas keeps its content", cropped && doc->Doc().w == 50 && doc->Doc().h == 39 && kept);
            expect("perspective crop past the horizon is one undo step", undoBack() && gUndoStack.size() == u0 && doc->Doc().w == W && doc->Doc().h == H);
            if (doc->FindLayer(rid) != nullptr)
            {
               doc->RemoveLayer(rid);
               doc->Commit();
            }
         }
      }
      // Vector tools (ai-tools Block 2). Simplify: a circle drawn as 200 anchors keeps its outline within 1 px on
      // at most 40% of them.
      {
         std::vector<float> ring;
         Scene2DNode::Shape c;
         c.type = Scene2DNode::Shape::kPath;
         c.closed = true;
         for (int i = 0; i < 200; i++)
         {
            const float t = i * 6.2831853f / 200.0f, x = 200.0f + 100.0f * std::cos(t), y = 200.0f + 100.0f * std::sin(t);
            ring.push_back(x);
            ring.push_back(y);
            for (int k = 0; k < 3; k++)
            {
               c.pts.push_back(x);
               c.pts.push_back(y);
            }
         }
         const bool ok = Scene2DNode::SimplifyShape(c, 1.0f);
         expect("simplify: nodes drop 60% or more", ok && c.Anchors() * 5 <= 200 * 2);
         expect("simplify: the outline stays within 1 px", ok && Scene2DNode::OutlineDistance(c, ring) <= 1.0f);
         // Shape Snap: a wobbly hand circle becomes an ellipse within 2 px of the one meant; a scrawled triangle, a
         // rectangle, a straight line, an arc and a five-point star are each recognised.
         std::vector<float> wob;
         for (int i = 0; i <= 120; i++)
         {
            const float t = i * 6.2831853f / 120.0f, r = 80.0f + 2.0f * std::sin(t * 7.0f);
            wob.push_back(300.0f + r * std::cos(t));
            wob.push_back(300.0f + r * std::sin(t));
         }
         Scene2DNode::Shape e;
         expect("shape snap: wobbly circle -> ellipse", Scene2DNode::SnapStroke(wob, false, e) == Scene2DNode::kSnapEllipse &&
                e.type == Scene2DNode::Shape::kEllipse && about(e.x0, 220) && about(e.y0, 220) && about(e.x1, 380) && about(e.y1, 380));
         expect("shape snap: held on, a circle exactly", Scene2DNode::SnapStroke(wob, true, e) == Scene2DNode::kSnapEllipse &&
                std::fabs((e.x1 - e.x0) - (e.y1 - e.y0)) < 0.01f);
         auto scrawl = [](std::initializer_list<float> c) {
            std::vector<float> v(c), out;
            const size_t n = v.size() / 2;
            for (size_t i = 0; i < n; i++)
               for (int k = 0; k < 20; k++)
               {
                  const float t = k / 20.0f, j = (float)(k % 3) - 1.0f;
                  out.push_back(v[i * 2] + (v[(i + 1) % n * 2] - v[i * 2]) * t + j * 0.7f);
                  out.push_back(v[i * 2 + 1] + (v[(i + 1) % n * 2 + 1] - v[i * 2 + 1]) * t);
               }
            out.push_back(v[0]);
            out.push_back(v[1]);
            return out;
         };
         expect("shape snap: triangle", Scene2DNode::SnapStroke(scrawl({ 100, 300, 200, 100, 300, 300 }), false, e) == Scene2DNode::kSnapTriangle);
         expect("shape snap: rectangle", Scene2DNode::SnapStroke(scrawl({ 100, 100, 300, 102, 301, 200, 99, 199 }), false, e) == Scene2DNode::kSnapRect &&
                e.type == Scene2DNode::Shape::kRect);
         std::vector<float> line, arc, star;
         for (int i = 0; i < 50; i++)
         {
            line.push_back(10.0f + i * 4.0f);
            line.push_back(20.0f + i * 2.0f + (float)(i % 2));
         }
         for (int i = 0; i < 60; i++)
         {
            arc.push_back(200.0f + 90.0f * std::cos(i * 3.1415926f / 60.0f));
            arc.push_back(200.0f + 90.0f * std::sin(i * 3.1415926f / 60.0f));
         }
         expect("shape snap: line", Scene2DNode::SnapStroke(line, false, e) == Scene2DNode::kSnapLine && e.type == Scene2DNode::Shape::kLine);
         expect("shape snap: arc", Scene2DNode::SnapStroke(arc, false, e) == Scene2DNode::kSnapArc);
         std::vector<float> pts;
         for (int i = 0; i < 10; i++)
         {
            const float a = i * 3.1415926f / 5.0f - 1.5707963f, r = i % 2 ? 40.0f : 100.0f;
            pts.push_back(300.0f + r * std::cos(a));
            pts.push_back(300.0f + r * std::sin(a));
         }
         std::vector<float> st;
         for (size_t i = 0; i < pts.size() / 2; i++)
            for (int k = 0; k < 20; k++)
            {
               const size_t j = (i + 1) % (pts.size() / 2);
               st.push_back(pts[i * 2] + (pts[j * 2] - pts[i * 2]) * k / 20.0f);
               st.push_back(pts[i * 2 + 1] + (pts[j * 2 + 1] - pts[i * 2 + 1]) * k / 20.0f);
            }
         st.push_back(pts[0]);
         st.push_back(pts[1]);
         expect("shape snap: star", Scene2DNode::SnapStroke(st, false, e) == Scene2DNode::kSnapStar);
         // Vector bucket: three crossing lines and a click inside become one closed triangle path under them; a click
         // outside every closed region adds nothing.
         Layer& l = doc->AddLayer(Kind::Vector, 0, 0);
         const int id = l.id;
         const float seg[3][4] = { { 50, 250, 350, 250 }, { 100, 300, 230, 50 }, { 300, 300, 170, 50 } };
         for (const auto& g : seg)
         {
            Scene2DNode::Shape ln;
            ln.type = Scene2DNode::Shape::kLine;
            ln.x0 = g[0], ln.y0 = g[1], ln.x1 = g[2], ln.y1 = g[3];
            ln.strokeOn = true;
            ln.width = 2.0f;
            l.shapes.push_back(ln);
         }
         doc->Commit();
         float bx = 0, by = 0;
         Layer* vl = doc->FindLayer(id);
         doc->BoxToDoc(*vl, 200, 200, bx, by);
         const float col[4] = { 1, 0, 0, 1 };
         const bool filled = doc->VectorFill(id, bx, by, 2.0f, col);
         vl = doc->FindLayer(id);
         bool tri = filled && vl->shapes.size() == 4 && vl->shapes[0].closed && vl->shapes[0].Anchors() <= 12;
         if (tri)
         {
            // Every anchor on the triangle's edges (apex near 200,108; base on y = 250).
            for (int k = 0; k < vl->shapes[0].Anchors() && tri; k++)
            {
               const float x = vl->shapes[0].pts[k * 6], y = vl->shapes[0].pts[k * 6 + 1];
               const float dBase = std::fabs(y - 250.0f);
               const float dL = std::fabs(250.0f * (x - 100.0f) + 130.0f * (y - 300.0f)) / std::hypot(250.0f, 130.0f);
               const float dR = std::fabs(250.0f * (x - 300.0f) - 130.0f * (y - 300.0f)) / std::hypot(250.0f, 130.0f);
               tri = std::min({ dBase, dL, dR }) <= 4.0f;
            }
         }
         expect("vector fill: three crossing lines + click -> a triangle path", tri);
         doc->BoxToDoc(*vl, 20, 20, bx, by);
         expect("vector fill: a click outside adds nothing", !doc->VectorFill(id, bx, by, 2.0f, col) && doc->FindLayer(id)->shapes.size() == 4);
         doc->RemoveLayer(id);
         doc->Commit();
         // Image Trace: a red disc and a black square on white come back as three filled paths, biggest first.
         const int tw = 120, th = 100;
         std::vector<uint8_t> img((size_t)tw * th * 4, 255);
         for (int y = 0; y < th; y++)
            for (int x = 0; x < tw; x++)
            {
               uint8_t* px = &img[((size_t)y * tw + x) * 4];
               if ((x - 40) * (x - 40) + (y - 50) * (y - 50) < 900)
                  px[1] = px[2] = 0;
               if (x > 80 && x < 110 && y > 20 && y < 50)
                  px[0] = px[1] = px[2] = 0;
            }
         Scene2DNode::TraceOpts to;
         to.colours = 3;
         std::vector<Scene2DNode::Shape> traced;
         const int got = Scene2DNode::TracePixels(img.data(), tw, th, to, traced);
         expect("trace: three regions", got == 3 && traced[0].fillC[1] > 0.9f && traced[1].fillC[0] > 0.9f && traced[1].fillC[1] < 0.1f &&
                traced[2].fillC[0] < 0.1f && traced[2].Anchors() <= 8);
         // Trace to Vector on a layer: a new vector layer above it, one undo step.
         const int tp = doc->AddPaintLayer();
         doc->FillPixels(tp, red, 1.0f);
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Trace to vector");
         const int tv = doc->TraceLayer(tp, ++sParFrame, to);
         const Layer* tl = doc->FindLayer(tv);
         expect("trace to vector: a vector layer of filled paths", tv != 0 && tl != nullptr && tl->kind == Kind::Vector && !tl->shapes.empty());
         expect("trace to vector is one undo step", undoBack() && gUndoStack.size() == undo0 && doc->FindLayer(tv) == nullptr);
         if (doc->FindLayer(tp) != nullptr)
         {
            doc->RemoveLayer(tp);
            doc->Commit();
         }
         // Shape Snap on a brush stroke: the scribble is thrown away and the snapped line painted in its place.
         const int sp = doc->AddPaintLayer();
         BrushEngine::Brush b = sBrush;
         b.size = 8.0f;
         b.opacity = 1.0f;
         b.flow = 1.0f;
         b.color[0] = b.color[1] = b.color[2] = 1.0f;
         bool repainted = false;
         if (doc->BeginPaint(sp, 0, b, W * 0.2f, H * 0.2f, 1.0f))
         {
            doc->PaintTo(W * 0.2f, H * 0.8f, 1.0f);
            const std::vector<float> straight = { W * 0.3f, H * 0.5f, W * 0.7f, H * 0.5f };
            repainted = doc->RepaintStroke(straight);
            doc->EndPaint();
         }
         doc->Commit();
         uint8_t on[4] = {}, off[4] = {};
         const bool read = pixel({ sp }, (int)(W * 0.5f), (int)(H * 0.5f), on) && pixel({ sp }, (int)(W * 0.2f), (int)(H * 0.6f), off);
         expect("shape snap: the stroke is repainted as the shape", repainted && read && on[3] > 200 && off[3] < 20);
         doc->RemoveLayer(sp);
         doc->Commit();
      }
      // Paths: a selected disc becomes the Work Path, comes back as the same selection, is saved, renamed, made the
      // clipping path (which follows the rename and the delete), fills and strokes a paint layer inside the
      // selection, moves, and converts to a shape layer while the saved path stays.
      {
         using SN = Scene2DNode;
         const float cx = W * 0.5f, cy = H * 0.5f, r = std::min(W, H) * 0.25f;
         doc->SelectEllipse(cx - r, cy - r, cx + r, cy + r, SN::kSelNew, 0.0f, false);
         const std::vector<uint8_t> disc = doc->SelectionPixels();
         const bool made = doc->MakeWorkPathFromSelection();
         const SN::DocPath* wp = doc->FindPath(SN::kWorkPath);
         expect("paths: make work path from the selection", made && wp != nullptr && wp->subs.size() == 1 && wp->subs[0].Anchors() <= 12);
         doc->Deselect();
         const bool back = doc->PathToSelection(SN::kWorkPath, SN::kSelNew, 0.0f, true);
         const std::vector<uint8_t>& sel = doc->SelectionPixels();
         size_t both = 0, either = 0;
         double cover = 0;
         for (size_t i = 0; back && i < sel.size() && i < disc.size(); i++)
         {
            both += disc[i] >= 128 && sel[i] >= 128;
            either += disc[i] >= 128 || sel[i] >= 128;
            cover += sel[i] / 255.0;
         }
         expect("paths: selection -> work path -> selection keeps the shape (IoU >= 0.98)", back && either > 0 && both >= 0.98 * either);
         expect("paths: the path's selection has the disc's area", back && std::fabs(cover - 3.14159265 * r * r) <= 0.01 * 3.14159265 * r * r);
         const bool saved = doc->RenamePath(SN::kWorkPath, "Path 1");
         expect("paths: save path names the work path", saved && doc->FindPath("Path 1") != nullptr && doc->FindPath(SN::kWorkPath) == nullptr);
         expect("paths: the work path cannot clip", !doc->SetClippingPath(SN::kWorkPath) && !doc->SetClippingPath("nope"));
         doc->SetClippingPath("Path 1");
         doc->RenamePath("Path 1", "Disc");
         expect("paths: the clipping path follows a rename", doc->ClippingPath() == "Disc" && !doc->RenamePath("Disc", SN::kWorkPath));
         // Fill Path inside a selection: the left half of the disc only, and the selection is the same afterwards.
         const int fp = doc->AddPaintLayer();
         doc->SelectRect(0, 0, cx, (float)H, SN::kSelNew, 0.0f, false);
         const bool fillOk = doc->FillPath("Disc", fp, red, 1.0f, 0.0f);
         uint8_t in[4] = {}, out[4] = {}, past[4] = {};
         const bool rd = pixel({ fp }, (int)(cx - r * 0.5f), (int)cy, in) && pixel({ fp }, (int)(cx + r * 0.5f), (int)cy, out) &&
                         pixel({ fp }, (int)(cx - r * 1.2f), (int)cy, past);
         expect("paths: fill path on a pixel layer", fillOk && rd && in[3] > 250 && in[0] > 250 && past[3] < 5);
         expect("paths: fill path stays inside the selection", rd && out[3] < 5 && doc->SelectionAt((int)(cx - r * 0.5f), (int)cy) > 0.99f &&
                doc->SelectionAt((int)(cx + r * 0.5f), (int)cy) < 0.01f);
         doc->Deselect();
         // Stroke Path with the brush: the outline is painted, the middle is not; one undo step.
         BrushEngine::Brush sb = sBrush;
         sb.size = 6.0f;
         sb.opacity = sb.flow = 1.0f;
         sb.color[0] = 1.0f, sb.color[1] = sb.color[2] = 0.0f;
         const int spl = doc->AddPaintLayer();
         doc->Commit();   // the panel commits after every edit (Touch); the checkpoint saves the committed text
         const size_t u0 = gUndoStack.size();
         PushUndoCheckpoint("Stroke path");
         const bool stroked = doc->StrokePath("Disc", spl, sb, false);
         doc->Commit();
         uint8_t rim[4] = {}, mid[4] = {};
         const bool rs = pixel({ spl }, (int)std::lround(cx + r), (int)cy, rim) && pixel({ spl }, (int)cx, (int)cy, mid);
         expect("paths: stroke path paints the outline", stroked && rs && rim[3] > 200 && mid[3] < 5);
         expect("paths: stroke path is one undo step", undoBack() && gUndoStack.size() == u0 && doc->FindPath("Disc") != nullptr);
         // Simulate Pressure: thin at both ends of an open line, full in the middle.
         SN::Shape ln;
         ln.type = SN::Shape::kPath;
         ln.pts = { W * 0.2f, H * 0.2f, W * 0.2f, H * 0.2f, W * 0.2f, H * 0.2f, W * 0.8f, H * 0.2f, W * 0.8f, H * 0.2f, W * 0.8f, H * 0.2f };
         doc->SetWorkPath({ ln });
         sb.size = 20.0f;
         const int tp2 = doc->AddPaintLayer();
         doc->StrokePath(SN::kWorkPath, tp2, sb, true);
         doc->Commit();
         uint8_t te[4] = {}, tm[4] = {};
         const bool tr = pixel({ tp2 }, (int)(W * 0.2f) + 3, (int)(H * 0.2f) + 7, te) && pixel({ tp2 }, (int)(W * 0.5f), (int)(H * 0.2f) + 7, tm);
         expect("paths: stroke path with simulate pressure tapers both ends", tr && tm[3] > 200 && te[3] < 50);
         // Out of range anchors are refused; a path far past the canvas still fills it, feathered.
         SN::Shape big;
         big.type = SN::Shape::kPath;
         big.closed = true;
         const float far = 50000.0f;
         const float corners[4][2] = { { -far, -far }, { far, -far }, { far, far }, { -far, far } };
         for (const auto& c : corners)
            for (int k = 0; k < 3; k++)
               big.pts.push_back(c[0]), big.pts.push_back(c[1]);
         SN::Shape huge = big;
         huge.pts[0] = 1.0e9f;
         expect("paths: anchors out of range are refused", !doc->SetWorkPath({ huge }));
         std::vector<uint8_t> bm;
         const bool bigOk = doc->SetWorkPath({ big }) && doc->PathMask(*doc->FindPath(SN::kWorkPath), bm, 8.0f, true);
         expect("paths: a path past the canvas fills it, feathered", bigOk && bm[(size_t)(H / 2) * W + W / 2] == 255);
         // A vector layer's hole stays a hole in its path.
         Layer& hv = doc->AddLayer(Kind::Vector, 0, 0);
         const int hid = hv.id;
         SN::Shape outer, hole;
         outer.type = SN::Shape::kRect;
         outer.x0 = W * 0.2f, outer.y0 = H * 0.2f, outer.x1 = W * 0.8f, outer.y1 = H * 0.8f;
         hole = outer;
         hole.type = SN::Shape::kEllipse;
         hole.x0 = W * 0.4f, hole.y0 = H * 0.4f, hole.x1 = W * 0.6f, hole.y1 = H * 0.6f;
         hole.op = SN::Shape::kSubtract;
         hv.shapes = { outer, hole };
         doc->Commit();
         const bool fromLayer = doc->MakeWorkPathFromLayer(hid) && doc->PathToSelection(SN::kWorkPath, SN::kSelNew, 0.0f, true);
         float hx = 0, hy = 0, rx = 0, ry = 0;
         doc->BoxToDoc(*doc->FindLayer(hid), W * 0.5f, H * 0.5f, hx, hy);
         doc->BoxToDoc(*doc->FindLayer(hid), W * 0.3f, H * 0.5f, rx, ry);
         expect("paths: a shape layer's path keeps its hole", fromLayer && doc->SelectionAt((int)hx, (int)hy) < 0.01f && doc->SelectionAt((int)rx, (int)ry) > 0.99f);
         doc->Deselect();
         // Move a saved path; Convert to Shape makes a shape layer and keeps the path; no path, no layer.
         const float x0 = doc->FindPath("Disc")->subs[0].pts[0];
         const float shift[6] = { 1, 0, 10, 0, 1, 0 };
         expect("paths: transform a saved path", doc->TransformPath("Disc", shift) && about(doc->FindPath("Disc")->subs[0].pts[0], x0 + 10.0f));
         const float col[4] = { 0, 0, 1, 1 };
         const size_t layers0 = doc->Layers().size();
         const int sv = doc->PathToShapeLayer("Disc", 0, col);
         const Layer* svl = doc->FindLayer(sv);
         expect("paths: convert to shape makes a shape layer and keeps the path", sv != 0 && svl != nullptr && svl->kind == Kind::Vector &&
                svl->shapes.size() == 1 && svl->shapes[0].fillOn && doc->FindPath("Disc") != nullptr);
         expect("paths: convert to shape needs a path", doc->PathToShapeLayer("nope", 0, col) == 0 && doc->Layers().size() == layers0 + 1);
         // Paths are part of the document: undo brings a deleted one back, and its clipping role.
         doc->Commit();
         PushUndoCheckpoint("Delete path");
         doc->DeletePath("Disc");
         expect("paths: delete clears the clipping path", doc->FindPath("Disc") == nullptr && doc->ClippingPath().empty());
         expect("paths: undo brings a deleted path back", undoBack() && doc->FindPath("Disc") != nullptr && doc->ClippingPath() == "Disc");
         for (int id : { fp, spl, tp2, hid, sv })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->DeletePath("Disc");
         doc->DeletePath(SN::kWorkPath);
         doc->Commit();
      }
      // Type on a path, inside a path, vertical and Warp Text: the glyphs are laid by the app, so the Work Path made
      // from them shows where every letter went.
      {
         using SN = Scene2DNode;
         auto bounds = [&](const SN::DocPath* p, float b[4])
         {
            b[0] = b[1] = 1e30f;
            b[2] = b[3] = -1e30f;
            if (p == nullptr)
               return false;
            for (const SN::Shape& s : p->subs)
               for (size_t i = 0; i + 1 < s.pts.size(); i += 6)
               {
                  b[0] = std::min(b[0], s.pts[i]);
                  b[2] = std::max(b[2], s.pts[i]);
                  b[1] = std::min(b[1], s.pts[i + 1]);
                  b[3] = std::max(b[3], s.pts[i + 1]);
               }
            return b[2] >= b[0];
         };
         auto line = [&](float x0, float y0, float x1, float y1)
         {
            SN::Shape s;
            s.type = SN::Shape::kPath;
            s.pts = { x0, y0, x0, y0, x0, y0, x1, y1, x1, y1, x1, y1 };
            return s;
         };
         // On a path: the letters stand on the line, start at its start and stay within it.
         const float py = H * 0.6f;
         doc->SetWorkPath({ line(W * 0.1f, py, W * 0.9f, py) });
         int err = -1;
         const int tp = doc->AddTypeOnPath(SN::kWorkPath, "Type", false, 0, &err);
         const Layer* tl = doc->FindLayer(tp);
         float b[4];
         const bool wp = tp > 0 && doc->MakeWorkPathFromText(tp) && bounds(doc->FindPath(SN::kWorkPath), b);
         expect("type: type attaches to a path at a document point", tp > 0 && err == SN::kTypePathOk && tl != nullptr && tl->typeMode == 1);
         // The baseline is on the path: the cap of the T reaches 0.7 em above it, the y and p descend below it.
         expect("type: work path and shape follow the glyphs on the path",
                wp && std::fabs(b[1] - (py - tl->fontSize * 0.7f)) <= 3.0f && b[3] > py + 2.0f && b[3] <= py + tl->fontSize * 0.3f && b[0] >= W * 0.1f - 2.0f && b[2] <= W * 0.9f + 2.0f);
         // Editing the type path moves the type with it.
         {
            Layer* el = doc->FindLayer(tp);
            std::vector<SN::Shape> moved = el->typePath;
            for (size_t i = 1; i < moved[0].pts.size(); i += 2)
               moved[0].pts[i] += 30.0f;
            float b2[4];
            const bool ok = doc->SetTypePath(tp, moved) == SN::kTypePathOk && doc->MakeWorkPathFromText(tp) &&
                            bounds(doc->FindPath(SN::kWorkPath), b2);
            expect("type: type follows its path when the path is edited", ok && about(b2[3] - b[3], 30.0f));
         }
         // A short open path hides what does not fit; a closed one never runs out.
         {
            Layer* el = doc->FindLayer(tp);
            std::vector<std::vector<float>> all, part;
            doc->TypeGlyphAnchors(*el, all);
            el->typePath = { line(0.0f, 0.0f, el->fontSize * 0.5f, 0.0f) };
            doc->Commit();
            doc->TypeGlyphAnchors(*doc->FindLayer(tp), part);
            expect("type: path end hides the overflow of an open path", !all.empty() && part.size() < all.size());
         }
         // Not finite, too many anchors, no path: each is its own error and changes nothing.
         {
            SN::Shape bad = line(0, 0, 10, 0);
            bad.pts[3] = std::nanf("");
            SN::Shape many;
            many.type = SN::Shape::kPath;
            many.pts.assign((size_t)(SN::kTypePathAnchorsMax + 1) * 6, 1.0f);
            expect("type: a path that is not finite is an error", doc->SetTypePath(tp, { bad }) == SN::kTypePathNotFinite);
            expect("type: too many anchors is its own error", doc->SetTypePath(tp, { many }) == SN::kTypePathTooManyAnchors);
            int e2 = 0;
            expect("type: no path, no type", doc->AddTypeOnPath("nope", "x", false, 0, &e2) == 0 && e2 == SN::kTypePathNoPath);
            Layer* el = doc->FindLayer(tp);
            el->typePath = { bad };
            expect("type: release with a path that is not finite is an error", !doc->ReleaseTypePath(tp) && el->typeMode == 1);
            el->typePath = { line(0, 0, 100, 0) };
            doc->Commit();
         }
         // PhotoCraft type_extra rows: the knot cap, path placement, the end's save form, and a vector mask apart.
         {
            SN::Shape cap;
            cap.type = SN::Shape::kPath;
            for (int i = 0; i <= SN::kTypePathAnchorsMax; i++)
               for (int k = 0; k < 3; k++)
                  cap.pts.push_back(i * 0.001f), cap.pts.push_back(50.0f);
            SN::Shape atCap = cap;
            atCap.pts.resize((size_t)SN::kTypePathAnchorsMax * 6);
            const bool capOk = doc->SetTypePath(tp, { atCap }) == SN::kTypePathOk &&
                               doc->SetTypePath(tp, { cap }) == SN::kTypePathTooManyAnchors &&
                               doc->FindLayer(tp)->typePath[0].pts.size() == (size_t)SN::kTypePathAnchorsMax * 6;
            fprintf(stderr, "PROBE type path cap: %d\n", (int)capOk);
            expect("parity: an edited type path keeps the knot cap", capOk);

            // A line (0,0)-(7,7): 7 sqrt 2 rounds up as a float; that float still means the end.
            doc->SetTypePath(tp, { line(0.0f, 0.0f, 7.0f, 7.0f) });
            const double len = doc->TypePathLength(*doc->FindLayer(tp));
            const float lenF = (float)len;
            const bool up = (double)lenF > len;
            const bool far1 = !doc->SetPathPlacement(tp, 0.0f, 9.95f, false), far2 = !doc->SetPathPlacement(tp, 0.0f, lenF + 0.1f, false);
            const bool atEnd = doc->SetPathPlacement(tp, 0.0f, lenF, false) && doc->FindLayer(tp)->pathEnd <= 1.0f &&
                               (double)doc->FindLayer(tp)->pathEnd * len <= len;
            const bool zero = doc->SetPathPlacement(tp, lenF, lenF, false) &&
                              doc->FindLayer(tp)->pathOffset == doc->FindLayer(tp)->pathEnd;
            const bool flipped = doc->SetPathPlacement(tp, 0.0f, lenF, true) && doc->FindLayer(tp)->pathFlip &&
                                 doc->FindLayer(tp)->pathOffset == 0.0f;
            fprintf(stderr, "PROBE path placement: up %d far %d %d end %d zero %d flip %d\n", (int)up, (int)far1, (int)far2,
                    (int)atEnd, (int)zero, (int)flipped);
            expect("parity: path placement noninteger line rounding upward and zero capacity",
                   up && far1 && far2 && atEnd && zero && flipped);

            // The end is written only when set; a file without it loads as "the path's end".
            Layer* el = doc->FindLayer(tp);
            el->pathEnd = -1.0f;
            el->pathFlip = false;
            doc->Commit();
            const std::string t0 = doc->DocText();
            doc->SetPathPlacement(tp, 0.0f, (float)len * 0.5f, false);
            const std::string t1 = doc->DocText();
            doc->SetDocText(t0);
            doc->Layers();
            const bool old = t0.find("tpend") == std::string::npos && doc->FindLayer(tp)->pathEnd < 0.0f;
            doc->SetDocText(t1);
            doc->Layers();
            const bool kept = t1.find("tpend") != std::string::npos && std::fabs(doc->FindLayer(tp)->pathEnd - 0.5f) < 1e-4f;
            doc->FindLayer(tp)->pathEnd = -1.0f;
            doc->Commit();
            fprintf(stderr, "PROBE path end save: old %d kept %d\n", (int)old, (int)kept);
            expect("parity: path end is backward compatible", old && kept);

            // A vector mask on type on a path: editing the mask leaves the type path, and the other way round.
            doc->SetTypePath(tp, { line(150.0f, 10.0f, 150.0f, 110.0f) });
            el = doc->FindLayer(tp);
            SN::Shape rect;
            rect.type = SN::Shape::kPath;
            rect.closed = true;
            const float rp[4][2] = { { 10, 10 }, { 200, 10 }, { 200, 100 }, { 10, 100 } };
            for (const auto& q : rp)
               for (int k = 0; k < 3; k++)
                  rect.pts.push_back(q[0]), rect.pts.push_back(q[1]);
            el->vmask = { rect };
            el->hasVMask = true;
            doc->Commit();
            const std::vector<float> tp0 = doc->FindLayer(tp)->typePath[0].pts;
            const bool m1 = doc->MovePathAnchor(tp, false, 0, 0, 10.0f, 0.0f) && doc->FindLayer(tp)->vmask[0].pts[0] == 20.0f &&
                            doc->FindLayer(tp)->typePath[0].pts == tp0;
            const bool m2 = doc->MovePathAnchor(tp, true, 0, 1, 20.0f, 0.0f) &&
                            about(doc->FindLayer(tp)->typePath[0].pts[6] - tp0[6], 20.0f) && doc->FindLayer(tp)->vmask[0].pts[0] == 20.0f;
            fprintf(stderr, "PROBE vmask vs type path: mask %d type %d\n", (int)m1, (int)m2);
            expect("parity: a vector mask on type on a path is edited not the type path", m1 && m2);
            el = doc->FindLayer(tp);
            el->vmask.clear();
            el->hasVMask = false;
            doc->SetTypePath(tp, { line(0, 0, 100, 0) });
         }
         expect("type: release turns type on a path into point text",
                doc->ReleaseTypePath(tp) && doc->FindLayer(tp)->typeMode == 0 && doc->FindLayer(tp)->typePath.empty());
         {
            // Fill Path maps the document path into the text's own space: each anchor, put back through the layer's
            // transform (turned and scaled here), lands where the document path had it.
            const int ft = doc->AddTextLayer("words in a box", 100.0f, 100.0f, 0.0f);
            Layer* fl = doc->FindLayer(ft);
            fl->angle = 30.0f;
            fl->sx = fl->sy = 1.5f;
            doc->Commit();
            SN::Shape sq;
            sq.type = SN::Shape::kPath;
            sq.closed = true;
            const float sp[4][2] = { { 100, 100 }, { 300, 100 }, { 300, 250 }, { 100, 250 } };
            for (const auto& q : sp)
               for (int k = 0; k < 3; k++)
                  sq.pts.push_back(q[0]), sq.pts.push_back(q[1]);
            doc->SetWorkPath({ sq });
            const bool att = doc->AttachTextToPath(ft, SN::kWorkPath, true) == SN::kTypePathOk;
            fl = doc->FindLayer(ft);
            int fw = 0, fh = 0;
            doc->TextSize(*fl, fw, fh);
            float worst = 0.0f;
            for (int i = 0; att && i < 4; i++)
            {
               float dx, dy;
               doc->BoxToDoc(*fl, fl->typePath[0].pts[i * 6] + fw * 0.5f, fl->typePath[0].pts[i * 6 + 1] + fh * 0.5f, dx, dy);
               worst = std::max(worst, std::hypot(dx - sp[i][0], dy - sp[i][1]));
            }
            fprintf(stderr, "PROBE fill path text space: attached %d worst %.4f px\n", (int)att, worst);
            expect("parity: fill path maps the path into text space", att && fl->typeMode == 2 && worst < 0.05f);
            doc->RemoveLayer(ft);
         }
         // Inside a closed path (area type): every letter inside, the overflow dropped; Release gives box text the
         // path's width; an open path cannot hold type.
         {
            SN::Shape box;
            box.type = SN::Shape::kPath;
            box.closed = true;
            const float r0[2] = { W * 0.3f, H * 0.3f }, r1[2] = { W * 0.7f, H * 0.7f };
            const float pts[4][2] = { { r0[0], r0[1] }, { r1[0], r0[1] }, { r1[0], r1[1] }, { r0[0], r1[1] } };
            for (const auto& p : pts)
               for (int k = 0; k < 3; k++)
                  box.pts.push_back(p[0]), box.pts.push_back(p[1]);
            doc->SetWorkPath({ box });
            std::string lorem;
            for (int i = 0; i < 60; i++)
               lorem += "word ";
            const int at = doc->AddTypeOnPath(SN::kWorkPath, lorem, true, 0, &err);
            float ab[4];
            const bool ok = at > 0 && doc->MakeWorkPathFromText(at) && bounds(doc->FindPath(SN::kWorkPath), ab);
            expect("type: fill path wraps text inside the work path in one step", ok && doc->FindLayer(at)->typeMode == 2);
            if (ok)
               fprintf(stderr, "PROBE area type bounds: %.1f %.1f %.1f %.1f inside %.1f %.1f %.1f %.1f\n", ab[0], ab[1], ab[2], ab[3], r0[0],
                       r0[1], r1[0], r1[1]);
            expect("type: area type stays inside its path", ok && ab[0] >= r0[0] - 2.0f && ab[2] <= r1[0] + 2.0f && ab[1] >= r0[1] - 2.0f &&
                   ab[3] <= r1[1] + 2.0f);
            const bool rel = doc->ReleaseTypePath(at);
            const Layer* rl = doc->FindLayer(at);
            expect("type: release turns area type into box text over the path",
                   rel && rl->typeMode == 0 && about(rl->boxW, r1[0] - r0[0]) && about(rl->x, r0[0]) && about(rl->y, r0[1]));
            doc->SetWorkPath({ line(0, 0, 50, 50) });
            int e3 = 0;
            expect("type: an open path cannot hold area type", doc->AddTypeOnPath(SN::kWorkPath, "x", true, 0, &e3) == 0 &&
                   e3 == SN::kTypePathNoPath);
            doc->RemoveLayer(at);
         }
         // Paragraph style on box text (PhotoCraft type_cmds set_style_paragraph_and_box): centred with a 20 px leading,
         // lines 20 px apart, pixels inside the 80 px box; then to point text and a 10 px move.
         {
            const int bt = doc->AddTextLayer("one two three four five six seven", W * 0.5f, H * 0.5f, 80.0f);
            SN::Layer* l = doc->FindLayer(bt);
            bool ok = l != nullptr;
            int w20 = 0, h20 = 0, w30 = 0, h30 = 0;
            if (ok)
            {
               l->fontSize = 12.0f;
               l->align = 1;
               l->leading = 20.0f / 12.0f;
               doc->Commit();
               doc->TextSize(*doc->FindLayer(bt), w20, h20);
               SN::Layer t = *doc->FindLayer(bt);
               t.leading = 30.0f / 12.0f;
               doc->TextSize(t, w30, h30);
            }
            const int gaps = (int)std::lround((h30 - h20) / 10.0f);
            const bool pitch = gaps >= 2 && std::abs((h30 - h20) - gaps * 10) <= 1;
            // Pixels stay inside the box: rasterize a copy and measure the inked columns.
            int inkW = 0;
            PushUndoCheckpoint("Rasterize");
            std::vector<uint8_t> px;
            int pw = 0, ph = 0;
            if (ok && doc->RasterizeLayer(bt) && doc->ReadPaint(bt, px, pw, ph))
            {
               int x0 = pw, x1 = -1;
               for (int y = 0; y < ph; y++)
                  for (int x = 0; x < pw; x++)
                     if (px[((size_t)y * pw + x) * 4 + 3] > 0)
                     {
                        x0 = std::min(x0, x);
                        x1 = std::max(x1, x);
                     }
               inkW = x1 >= x0 ? x1 - x0 + 1 : 0;
            }
            ok = ok && undoBack() && doc->FindLayer(bt)->kind == SN::Kind::Text && doc->FindLayer(bt)->align == 1;
            const bool toPoint = ok && doc->ConvertTextKind(bt, false) && doc->FindLayer(bt)->boxW == 0.0f;
            float moved = 0.0f;
            if (toPoint)
            {
               const float x0 = doc->FindLayer(bt)->x;
               doc->FindLayer(bt)->x += 10.0f;
               doc->Commit();
               moved = doc->FindLayer(bt)->x - x0;
            }
            fprintf(stderr, "PROBE para box: h20 %d h30 %d gaps %d ink %d point %d moved %.1f\n", h20, h30, gaps, inkW, toPoint, moved);
            expect("parity: set style paragraph and box", ok && pitch && inkW > 0 && inkW <= 82 && toPoint && moved == 10.0f);
            doc->RemoveLayer(bt);
         }
         // Anti-alias and orientation (PhotoCraft type_extra_cmds tests): each is one undo step; with anti-aliasing off
         // the glyphs are only fully covered or empty pixels.
         {
            const int at = doc->AddTextLayer("Aa", W * 0.5f, H * 0.5f, 0.0f);
            const int aa0 = doc->FindLayer(at)->aaMode;
            PushUndoCheckpoint("Anti-alias");
            doc->FindLayer(at)->aaMode = 2;
            doc->Commit();
            PushUndoCheckpoint("Rasterize");
            bool binary = doc->RasterizeLayer(at);
            std::vector<uint8_t> px;
            int pw = 0, ph = 0, solid = 0;
            binary = binary && doc->ReadPaint(at, px, pw, ph) && !px.empty();
            for (size_t i = 3; binary && i < px.size(); i += 4)
            {
               binary = px[i] == 0 || px[i] == 255;
               solid += px[i] == 255 ? 1 : 0;
            }
            const bool back = undoBack() && doc->FindLayer(at) != nullptr && doc->FindLayer(at)->kind == SN::Kind::Text &&
                              doc->FindLayer(at)->aaMode == 2;
            PushUndoCheckpoint("Vertical type");
            const bool vert = doc->SetVerticalType(at, true);
            const bool undoV = undoBack() && !doc->FindLayer(at)->vertical;
            const bool undoA = undoBack() && doc->FindLayer(at)->aaMode == aa0;
            fprintf(stderr, "PROBE type aa: binary %d solid %d back %d vert %d undoV %d undoA %d\n", binary, solid, back, vert, undoV, undoA);
            expect("parity: anti alias and orientation are one step each", binary && solid > 0 && back && vert && undoV && undoA);
            doc->RemoveLayer(at);
         }
         // Vertical type: two letters stack into a column taller than wide; one undo step each way.
         {
            const int vt = doc->AddTextLayer("AB", W * 0.5f, H * 0.5f, 0.0f);
            int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
            doc->TextSize(*doc->FindLayer(vt), w0, h0);
            PushUndoCheckpoint("Vertical type");
            const bool set = doc->SetVerticalType(vt, true);
            doc->TextSize(*doc->FindLayer(vt), w1, h1);
            expect("type: vertical orientation renders a column", set && w0 > h0 && h1 > w1);
            expect("type: orientation is one step", undoBack() && !doc->FindLayer(vt)->vertical);
            // Warp Text: Arc makes the line taller, Convert to Shape keeps the warp, undo takes it off.
            int wa = 0, ha = 0;
            PushUndoCheckpoint("Warp text");
            const bool warped = doc->SetWarpText(vt, 1, 50.0f, 0.0f, 0.0f, false);
            doc->TextSize(*doc->FindLayer(vt), wa, ha);
            expect("type: warp style on type is warp text", warped && ha > h0 + 2 && doc->FindLayer(vt)->warpStyle == 1);
            expect("type: a bad warp style is refused", !doc->SetWarpText(vt, SN::kWarpStyleCount, 50.0f, 0.0f, 0.0f, false));
            {
               // PhotoCraft: Warp Text has no cylinder; the cylinder needs its own values, so a type layer refuses it.
               const int before = doc->FindLayer(vt)->warpStyle;
               const bool cyl = doc->SetWarpText(vt, SN::kWarpStyleCount - 1, 50.0f, 0.0f, 0.0f, false);
               std::fprintf(stderr, "PROBE cylinder style: refused=%d style kept=%d\n", (int)!cyl, doc->FindLayer(vt)->warpStyle);
               expect("parity: cylinder style needs its values", !cyl && doc->FindLayer(vt)->warpStyle == before &&
                                                                     std::string(SN::WarpStyleName(SN::kWarpStyleCount - 1)) == "Cylinder");
            }
            expect("type: warp text undoes", undoBack() && doc->FindLayer(vt)->warpStyle == 0);
            doc->RemoveLayer(vt);
         }
         // Arc on a paint layer: a band across the middle sags at its ends; one undo step.
         {
            const int pl = doc->AddPaintLayer();
            doc->SelectRect(0, H * 0.45f, (float)W, H * 0.55f, SN::kSelNew, 0.0f, false);
            doc->FillPixels(pl, red, 1.0f);
            doc->Deselect();
            uint8_t e0[4] = {}, e1[4] = {}, c1[4] = {};
            pixel({ pl }, (int)(W * 0.03f), (int)(H * 0.5f), e0);
            PushUndoCheckpoint("Warp style");
            const bool arc = doc->WarpLayerStyle(pl, 1, 50.0f, 0.0f, 0.0f, false);
            doc->Commit();
            pixel({ pl }, (int)(W * 0.03f), (int)(H * 0.5f), e1);
            pixel({ pl }, (int)(W * 0.5f), (int)(H * 0.5f), c1);
            expect("type: arc warps pixels", arc && e0[3] > 200 && e1[3] < 100 && c1[3] > 200);
            uint8_t e2[4] = {};
            const bool und = undoBack();
            pixel({ pl }, (int)(W * 0.03f), (int)(H * 0.5f), e2);
            expect("type: arc warp undoes", und && e2[3] > 200);
            expect("type: cylinder style needs a paint layer", !doc->WarpLayerStyle(tp, 16, 50.0f, 0.0f, 0.0f, false));
            doc->RemoveLayer(pl);
         }
         doc->RemoveLayer(tp);
         doc->DeletePath(SN::kWorkPath);
         doc->Commit();
      }
      // Pass Through at 50%: an Invert inside still sees the red below, so red mixes with cyan to grey (Photoshop).
      {
         const int p = doc->AddPaintLayer();
         doc->FillPixels(p, red, 1.0f);
         Layer& inv = doc->AddLayer(Kind::Adjust, 0, p);
         inv.adjType = Scene2DNode::kAdjInvert;
         inv.adjAmt = inv.adjTo = 1.0f;
         const int iid = inv.id;
         const int g = doc->GroupLayers({ iid });
         if (Layer* gl = doc->FindLayer(g))
         {
            gl->blend = Scene2DNode::kPassThrough;
            gl->opacity = 0.5f;
         }
         doc->Commit();
         uint8_t c[4] = {};
         // The mix happens in the document's blend space: linear light by default (0.5 -> 188), gamma as Photoshop (128).
         const bool keepLinear = doc->Doc().linear;
         doc->Doc().linear = false;
         doc->Commit();
         expect("parity: a 50% pass-through group's adjustment still sees below",
                g != 0 && pixel({ p, g }, 10, 10, c) && std::abs(c[0] - 128) <= 6 && std::abs(c[1] - 128) <= 6 && std::abs(c[2] - 128) <= 6);
         doc->Doc().linear = true;
         doc->Commit();
         expect("panel: a 50% pass-through group mixes in linear light (188)",
                pixel({ p, g }, 10, 10, c) && std::abs(c[0] - 188) <= 6 && std::abs(c[1] - 188) <= 6 && std::abs(c[2] - 188) <= 6);
         doc->Doc().linear = keepLinear;
         doc->Commit();
         // A locked group locks what is in it: no fill reaches a layer inside.
         const int q = doc->AddPaintLayer();
         const int lg = doc->GroupLayers({ q });
         if (Layer* gl = doc->FindLayer(lg))
            gl->lock = Scene2DNode::kLockAll;
         expect("parity: a locked group's layer takes no fill", lg != 0 && !doc->FillPixels(q, red, 1.0f));
         for (int id : { lg, g, p })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
   }
   return true;
}
} // namespace app
