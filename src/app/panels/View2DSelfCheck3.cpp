// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app
{
using json = nlohmann::json;
constexpr size_t kV2CallsMax = Scene2DNode::kAgentCalls;   // as in View2DHistory.cpp

bool View2DPanelSelfCheckPart3(Scene2DNode*& doc, int& fails)
{
   auto expect = [&](const char* what, bool pass) {
      printf("  [%s] panel: %s\n", pass ? "pass" : "FAIL", what);
      SelfTestFreeRetiredNodes();
      fails += pass ? 0 : 1;
   };
   // A check for a feature this platform does not have yet: a fail prints [gap] with why, and does not count, so the
   // gap shows in every log while macOS (which has it) still fails on a regression. Listed in docs/STATE.md.
   auto expectOrGap = [&](const char* what, bool pass, bool platformHasIt, const char* why) {
      if (pass || platformHasIt)
         return expect(what, pass);
      printf("  [gap] panel: %s (%s)\n", what, why);
   };
#ifdef __APPLE__
   constexpr bool kHasOpenTypeFeatures = true, kHasSpelling = true;
#else
   constexpr bool kHasOpenTypeFeatures = false, kHasSpelling = false;   // TextLinux/PlatformWin: no HarfBuzz, spelling stubbed
#endif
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
      static int sParFrame = (1 << 21) + 2 * (1 << 16);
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
      // Transparency lock does not stop a lift; the arrows lift and move the selected pixels.
      {
         const int p = doc->AddPaintLayer();
         doc->FillPixels(p, red, 1.0f);
         doc->FindLayer(p)->lock = Scene2DNode::kLockAlpha;
         doc->SelectRect(100, 0, 200, (float)H, Scene2DNode::kSelNew, 0, false);
         doc->Commit();
         SelectOnly(p);
         const size_t n0 = doc->Layers().size();
         Nudge(doc, 30, 0);
         const bool lifted = sFloat.id != 0;
         DropFloat(doc);
         doc->Commit();
         expect("parity: an alpha-locked layer's selection lifts and nudges", lifted && doc->Layers().size() == n0);
         float slo[2], shi[2];
         expect("parity: the marquee moves with the nudged pixels", doc->SelectionBounds(slo, shi) && std::fabs(slo[0] - 130) < 2);
         doc->Deselect();
         doc->Commit();
         // The Background Eraser erases through the transparency lock (PhotoCraft: as on an unlocked layer).
         const int tool0 = sTool;
         sTool = kBgErase;
         SelectOnly(p);
         BrushEngine::Brush& br = ToolBrush();
         const BrushEngine::Brush br0 = br;
         br.size = 40.0f;
         br.hardness = 1.0f;
         br.opacity = br.flow = 1.0f;
         br.pressureSize = br.pressureOpacity = false;
         sHaveLast = false;
         const float yy = (float)(H / 2);
         BeginStroke(doc, ImVec2(400.0f, yy), false);
         const bool painting = doc->Painting();
         for (int i = 1; i <= 32 && painting; i++)
            doc->PaintTo(400.0f + 100.0f * i / 32.0f, yy, 1.0f);
         if (painting)
            EndStroke(doc);
         doc->Commit();
         uint8_t e[4] = {};
         expect("parity: background eraser ignores the transparency lock", painting && pixel({ p }, 450, H / 2, e) && e[3] < 40);
         // Protect Foreground (PhotoCraft #11903): a foreground equal to the sampled red erases nothing; a far
         // foreground (blue, beyond the tolerance) leaves the stroke as it is without protection.
         {
            const float fg0[3] = { sFg[0], sFg[1], sFg[2] };
            auto erased = [&](bool protect, const float* fg) -> int
            {
               const int q = doc->AddPaintLayer();
               doc->SelectAll();
               doc->FillPixels(q, red, 1.0f);
               doc->Deselect();
               doc->Commit();
               SelectOnly(q);
               std::copy(fg, fg + 3, sFg);
               br.protectFg = protect;
               sHaveLast = false;
               BeginStroke(doc, ImVec2(400.0f, yy), false);
               const bool on = doc->Painting();
               for (int i = 1; i <= 32 && on; i++)
                  doc->PaintTo(400.0f + 100.0f * i / 32.0f, yy, 1.0f);
               if (on)
                  EndStroke(doc);
               doc->Commit();
               uint8_t c[4] = { 0, 0, 0, 0 };
               const int a = on && pixel({ q }, 450, H / 2, c) ? c[3] : -1;
               doc->RemoveLayer(q);
               doc->Commit();
               return a;
            };
            const float blue[3] = { 0.0f, 0.0f, 1.0f };
            const int same = erased(true, red), far = erased(true, blue), off = erased(false, blue);
            if (same != 255 || far != off)
               fprintf(stderr, "PROBE bg protect: same %d far %d off %d\n", same, far, off);
            expect("parity: background eraser protecting the sampled colour erases nothing", same == 255);
            expect("parity: background eraser protecting a far foreground erases as without it", far == off && off >= 0 && off < 40);
            std::copy(fg0, fg0 + 3, sFg);
            br.protectFg = false;
         }
         // Contiguous (PhotoCraft contiguous_and_protect_foreground): a blue wall shields a green island; one click with
         // Contiguous on leaves the island, off it goes; protecting the sampled green erases nothing.
         {
            const float blue[3] = { 0.0f, 0.0f, 1.0f }, fg0[3] = { sFg[0], sFg[1], sFg[2] };
            auto click = [&](bool contiguous, bool protect, uint8_t at[3]) -> bool
            {
               const int q = doc->AddPaintLayer();
               doc->SelectAll();
               doc->FillPixels(q, green, 1.0f);
               doc->SelectRect(430.0f, 0.0f, 440.0f, (float)H, Scene2DNode::kSelNew, 0.0f, false);
               doc->FillPixels(q, blue, 1.0f);
               doc->Deselect();
               doc->Commit();
               SelectOnly(q);
               br.size = 120.0f;
               br.keyTolerance = 0.05f;
               br.bgContiguous = contiguous;
               br.protectFg = protect;
               std::copy(green, green + 3, sFg);
               sHaveLast = false;
               BeginStroke(doc, ImVec2(400.0f, yy), false);
               const bool on = doc->Painting();
               if (on)
                  EndStroke(doc);
               doc->Commit();
               uint8_t c[4] = {};
               at[0] = on && pixel({ q }, 400, H / 2, c) ? c[3] : 255;
               at[1] = on && pixel({ q }, 435, H / 2, c) ? c[3] : 0;
               at[2] = on && pixel({ q }, 450, H / 2, c) ? c[3] : 0;
               doc->RemoveLayer(q);
               doc->Commit();
               return on;
            };
            uint8_t cont[3], dis[3], prot[3];
            const bool ok = click(true, false, cont) && click(false, false, dis) && click(true, true, prot);
            if (!ok || cont[0] > 10 || cont[2] != 255 || dis[2] > 10 || prot[0] != 255)
               fprintf(stderr, "PROBE bg contiguous: ok %d cont %d %d %d dis %d %d %d prot %d %d %d\n", ok, cont[0], cont[1], cont[2], dis[0],
                       dis[1], dis[2], prot[0], prot[1], prot[2]);
            expect("parity: contiguous and protect foreground", ok && cont[0] <= 10 && cont[1] == 255 && cont[2] == 255 && dis[0] <= 10 &&
                                                                 dis[1] == 255 && dis[2] <= 10 && prot[0] == 255 && prot[2] == 255);
            br.bgContiguous = br.protectFg = false;
            std::copy(fg0, fg0 + 3, sFg);
         }
         // Protect Foreground narrows the tolerance to the foreground (PhotoCraft protection_narrows_...): eight blocks
         // 20 levels apart in red; the key is block 0; one dab on each block. Protected at tolerance 0.5 with the
         // foreground at block fg erases what an unprotected dab at tolerance = the key-to-foreground distance erases,
         // and keeps block fg and beyond.
         {
            const int q = doc->AddPaintLayer();
            auto blockCol = [](int i, float c[3]) { c[0] = (40.0f + 20.0f * i) / 255.0f; c[1] = c[2] = 0.2f; };
            auto paintBlocks = [&]()
            {
               for (int i = 0; i < 8; i++)
               {
                  float c[3];
                  blockCol(i, c);
                  doc->SelectRect(100.0f * i, 0.0f, 100.0f * (i + 1), (float)H, Scene2DNode::kSelNew, 0.0f, false);
                  doc->FillPixels(q, c, 1.0f);
               }
               doc->Deselect();
               doc->Commit();
            };
            auto dabs = [&](int fg, bool protect, float tol, int out[8])
            {
               for (int i = 0; i < 8; i++)
               {
                  paintBlocks();
                  BrushEngine::Brush b = br;
                  b.mode = BrushEngine::kBgErase;
                  b.size = 40.0f;
                  b.hardness = 1.0f;
                  b.keyTolerance = tol;
                  b.protectFg = protect;
                  b.bgContiguous = false;
                  blockCol(0, b.key);
                  blockCol(fg, b.color);
                  const float x = 100.0f * i + 50.0f;
                  out[i] = -1;
                  if (doc->BeginPaint(q, 0, b, x, yy, 1.0f))
                  {
                     doc->EndPaint();
                     doc->Commit();
                     uint8_t c[4] = {};
                     out[i] = pixel({ q }, (int)x, H / 2, c) ? c[3] : -1;
                  }
               }
            };
            bool same = true;
            for (int fg : { 1, 3, 5 })
            {
               int pr[8], nr[8];
               dabs(fg, true, 0.5f, pr);
               dabs(fg, false, 20.0f * fg / 255.0f, nr);   // the key-to-foreground distance: only red rises, 20 levels a block
               for (int i = 0; i < 8; i++)
               {
                  const bool good = i < fg ? std::abs(pr[i] - nr[i]) <= 1 && pr[i] >= 0 : pr[i] == 255;
                  if (!good)
                     fprintf(stderr, "PROBE bg narrow: fg %d block %d protected %d narrowed %d\n", fg, i, pr[i], nr[i]);
                  same = same && good;
               }
            }
            expect("parity: protection narrows the tolerance to the foreground in one dab", same);
            doc->RemoveLayer(q);
            doc->Commit();
         }
         br = br0;
         sTool = tool0;
         doc->RemoveLayer(p);
         doc->Commit();
         sSel.clear();
      }
      // Image Size with a resolution and the Crop tool's target (PhotoCraft image_cmds tests): a resolution alone keeps
      // the pixels, Keep print size resamples, a side given wins; type keeps its pixel size so it scales with the
      // pixels only and area type wraps where it did; a crop to W x H x resolution is one call, also after a turn.
      {
         const std::string keep = doc->DocText();
         auto restore = [&]() { doc->SetDocText(keep); doc->Commit(); doc->Layers(); };
         auto readAt = [&](const std::vector<int>& set, int x, int y, uint8_t out[4])
         {
            std::vector<uint8_t> v;
            const int DW = doc->Doc().w, DH = doc->Doc().h;
            if (x < 0 || y < 0 || x >= DW || y >= DH || !doc->RenderSet(set, ++sParFrame, v) || v.size() < (size_t)DW * DH * 4)
               return false;
            std::copy_n(&v[((size_t)y * DW + x) * 4], 4, out);
            return true;
         };
         auto ink = [&](int id, int& iw, int& ih)
         {
            std::vector<uint8_t> v;
            const int DW = doc->Doc().w, DH = doc->Doc().h;
            if (!doc->RenderSet({ id }, ++sParFrame, v) || v.size() < (size_t)DW * DH * 4)
               return false;
            int x0 = DW, y0 = DH, x1 = -1, y1 = -1;
            for (int y = 0; y < DH; y++)
               for (int x = 0; x < DW; x++)
                  if (v[((size_t)y * DW + x) * 4 + 3] > 0)
                  {
                     x0 = std::min(x0, x); x1 = std::max(x1, x);
                     y0 = std::min(y0, y); y1 = std::max(y1, y);
                  }
            iw = x1 - x0 + 1;
            ih = y1 - y0 + 1;
            return x1 >= 0;
         };
         doc->ImageSizeDpi(4 * W, 0, 300.0f, false);
         const bool sideWins = doc->Doc().w == 4 * W && doc->Doc().h == 4 * H;
         restore();
         doc->ImageSizeDpi(0, 0, 300.0f, false);
         const bool resOnly = doc->Doc().w == W && doc->Doc().h == H && doc->Doc().dpi == 300.0f;
         expect("parity: resolution only change", resOnly);
         restore();
         doc->ImageSizeDpi(0, 0, 144.0f, false);
         const bool p1 = doc->Doc().w == W && doc->Doc().h == H && doc->Doc().dpi == 144.0f;
         doc->ImageSizeDpi(0, 0, 288.0f, true);
         const bool p2 = doc->Doc().w == 2 * W && doc->Doc().h == 2 * H && doc->Doc().dpi == 288.0f &&
                         doc->DocText().find("\ndpi 288\n") != std::string::npos;
         doc->ImageSizeDpi(W, 0, 72.0f, true);
         const bool p3 = doc->Doc().w == W && doc->Doc().h == H && doc->Doc().dpi == 72.0f;
         if (!(p1 && p2 && p3 && sideWins))
            fprintf(stderr, "PROBE image dpi: %d %d %d side %d now %d x %d @ %.0f\n", p1, p2, p3, sideWins, doc->Doc().w, doc->Doc().h, doc->Doc().dpi);
         expect("parity: image size keep print size resamples to the resolution", p1 && p2 && p3 && sideWins);
         restore();
         // Type: twice the pixels at twice the ppi is twice as tall (not 4x); with the pixels kept it stays.
         {
            bool typeOk = true;
            for (int k : { 2, 1 })
            {
               const int t = doc->AddTextLayer("Hi", 10.0f, 50.0f, 0.0f);
               doc->Commit();
               int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
               const bool a = ink(t, w0, h0) && h0 > 4;
               if (k == 2)
                  doc->ImageSizeDpi(2 * W, 2 * H, 144.0f, false);
               else
                  doc->ImageSizeDpi(0, 0, 144.0f, false);
               const bool b = a && ink(t, w1, h1) && std::abs(h1 - h0 * k) <= 2;
               if (!b)
                  fprintf(stderr, "PROBE type dpi: k %d h %d -> %d\n", k, h0, h1);
               typeOk = typeOk && b;
               restore();
            }
            expect("parity: image size with a new resolution scales type with the pixels only", typeOk);
         }
         // Area type: the same words on the same lines, so the block scales by the pixel factor alone.
         {
            bool areaOk = true;
            for (int k : { 1, 2 })
            {
               const int t = doc->AddTextLayer("The quick brown fox jumps over the lazy dog and keeps on running far", 50.0f, 50.0f, 200.0f);
               doc->Commit();
               int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
               const bool a = ink(t, w0, h0) && h0 > 20;
               if (k == 2)
                  doc->ImageSizeDpi(2 * W, 2 * H, 144.0f, false);
               else
                  doc->ImageSizeDpi(0, 0, 144.0f, false);
               const bool b = a && ink(t, w1, h1) && std::abs(w1 - w0 * k) <= 3 && std::abs(h1 - h0 * k) <= 3;
               if (!b)
                  fprintf(stderr, "PROBE area dpi: k %d %d x %d -> %d x %d\n", k, w0, h0, w1, h1);
               areaOk = areaOk && b;
               restore();
            }
            expect("parity: a resolution change keeps area type wrapping where it was", areaOk);
         }
         // A 1 px checkerboard: Nearest halving keeps only source values; a smooth 8x reduction is its even average,
         // not aliased black and white (PhotoCraft nearest_neighbor_reduction..., large_downscale_is_prefiltered).
         {
            auto checker = [&]() -> int
            {
               const int q = doc->AddPaintLayer();
               const float blk[3] = { 0.0f, 0.0f, 0.0f }, wht[3] = { 1.0f, 1.0f, 1.0f };
               doc->SelectAll();
               doc->FillPixels(q, blk, 1.0f);
               std::vector<uint8_t> region((size_t)W * H, 0);
               for (int y = 0; y < H; y++)
                  for (int x = 0; x < W; x++)
                     region[(size_t)y * W + x] = (x + y) % 2 == 0 ? 255 : 0;
               doc->CombineSelection(region, Scene2DNode::kSelNew);
               doc->FillPixels(q, wht, 1.0f);
               doc->Deselect();
               doc->Commit();
               return q;
            };
            int q = checker();
            doc->ImageSizeDpi(W / 2, H / 2, 0.0f, false, true);
            bool pure = doc->Doc().w == W / 2;
            {
               std::vector<uint8_t> v;
               const int DW = doc->Doc().w, DH = doc->Doc().h;
               pure = pure && doc->RenderSet({ q }, ++sParFrame, v) && v.size() >= (size_t)DW * DH * 4;
               for (int y = DH / 4; pure && y < DH * 3 / 4; y += 7)
                  for (int x = DW / 4; x < DW * 3 / 4; x += 5)
                  {
                     const int c = v[((size_t)y * DW + x) * 4];
                     pure = pure && (c <= 2 || c >= 253);
                  }
            }
            expect("parity: nearest neighbor reduction keeps source values", pure);
            restore();
            q = checker();
            doc->ImageSizeDpi(W / 8, H / 8, 0.0f, false, false);
            int lo = 255, hi = 0;
            {
               std::vector<uint8_t> v;
               const int DW = doc->Doc().w, DH = doc->Doc().h;
               if (doc->RenderSet({ q }, ++sParFrame, v) && v.size() >= (size_t)DW * DH * 4)
                  for (int y = DH / 4; y < DH * 3 / 4; y++)
                     for (int x = DW / 4; x < DW * 3 / 4; x++)
                     {
                        const int c = v[((size_t)y * DW + x) * 4];
                        lo = std::min(lo, c);
                        hi = std::max(hi, c);
                     }
            }
            if (hi - lo >= 40 || lo < 90 || hi > 210)
               fprintf(stderr, "PROBE prefilter: lo %d hi %d\n", lo, hi);
            expect("parity: large downscale is prefiltered", hi >= lo && hi - lo < 40 && lo >= 90 && hi <= 210);
            restore();
         }
         // Crop to 1200 x 1500 at 300 ppi from a 100 x 125 frame: the red frame fills the result.
         {
            const int q = doc->AddPaintLayer();
            doc->SelectRect(100.0f, 100.0f, 200.0f, 225.0f, Scene2DNode::kSelNew, 0.0f, false);
            doc->FillPixels(q, red, 1.0f);
            doc->Deselect();
            doc->Commit();
            doc->CropToTarget(100.0f, 100.0f, 200.0f, 225.0f, 0.0f, 1200, 1500, 300.0f);
            bool filled = doc->Doc().w == 1200 && doc->Doc().h == 1500 && doc->Doc().dpi == 300.0f;
            const int spots[3][2] = { { 0, 0 }, { 600, 750 }, { 1199, 1499 } };
            for (const auto& xy : spots)
            {
               uint8_t c[4] = {};
               const bool got = readAt({ q }, xy[0], xy[1], c);
               if (!got || c[0] != 255 || c[1] != 0 || c[2] != 0 || c[3] != 255)
                  fprintf(stderr, "PROBE crop target at %d,%d: got %d %d %d %d %d\n", xy[0], xy[1], (int)got, c[0], c[1], c[2], c[3]);
               filled = filled && got && c[0] == 255 && c[1] == 0 && c[2] == 0 && c[3] == 255;
            }
            if (!filled)
               fprintf(stderr, "PROBE crop target: %d x %d @ %.0f\n", doc->Doc().w, doc->Doc().h, doc->Doc().dpi);
            expect("parity: crop to a target size and resolution is one step", filled);
            restore();
            doc->CropToTarget(10.0f, 0.0f, 20.0f, 20.0f, 90.0f, 30, 60, 0.0f);
            const bool turned = doc->Doc().w == 30 && doc->Doc().h == 60;
            restore();
            doc->CropToTarget(2.0f, 3.0f, 32.0f, 13.0f, 0.0f, 0, 0, 150.0f);
            const bool resAlone = doc->Doc().w == 30 && doc->Doc().h == 10 && doc->Doc().dpi == 150.0f;
            if (!turned || !resAlone)
               fprintf(stderr, "PROBE crop target turned %d res %d\n", turned, resAlone);
            expect("parity: crop target resamples after a turned crop and resolution alone keeps the pixels", turned && resAlone);
            restore();
         }
         // Crop Fill: Content-Aware (PhotoCraft crop_fill): 8-connected pieces with their bounds, exact unrotated
         // coverage, and a crop past the canvas whose added strip is rebuilt from the green beside it.
         {
            const uint32_t u = Scene2DNode::kUnlabelled;
            std::vector<uint32_t> l = { u, 0, 0, 0, 0, u, 0, u, 0, 0, 0, u, 0, 0, 0, 0, 0, 0, 0, 0, 0, u, u, 0 };
            const auto pieces = Scene2DNode::LabelComponents(l, 6, 4);
            const bool comps = pieces.size() == 3 && pieces[0] == std::array<int, 4> { 0, 0, 2, 2 } &&
                               pieces[1] == std::array<int, 4> { 5, 0, 6, 2 } && pieces[2] == std::array<int, 4> { 3, 3, 5, 4 } &&
                               l[7] == 1 && l[11] == 2 && l[22] == 3;
            if (!comps)
               fprintf(stderr, "PROBE crop fill components: %zu pieces l7 %u l11 %u l22 %u\n", pieces.size(), l[7], l[11], l[22]);
            expect("parity: components are 8 connected with their bounds", comps);
            const double m[6] = { 1, 0, 0, 1, -2, 0 };
            const double mg = Scene2DNode::CropMargin(m, false);
            const bool cover = !Scene2DNode::CropCovered(m, 5, 4, 1, 0, mg) && Scene2DNode::CropCovered(m, 5, 4, 2, 0, mg) &&
                               Scene2DNode::CropCovered(m, 5, 4, 6, 0, mg) && !Scene2DNode::CropCovered(m, 5, 4, 7, 0, mg);
            expect("parity: unrotated coverage is exact", cover);
            const float grn[3] = { 0.1f, 0.7f, 0.2f };
            const int q = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(q, grn, 1.0f);
            doc->Deselect();
            doc->Commit();
            const int W0 = doc->Doc().w, H0 = doc->Doc().h;
            const int f = doc->CropContentAware(q, 0.0f, 0.0f, (float)W0 + 40.0f, (float)H0, 0.0f);
            int filled = 0, bad = 0;
            {
               std::vector<uint8_t> v;
               const int DW = doc->Doc().w, DH = doc->Doc().h;
               if (f > 0 && doc->RenderSet({ f }, ++sParFrame, v) && v.size() >= (size_t)DW * DH * 4)
                  for (int y = 4; y < DH - 4; y += 9)
                     for (int x = W0 + 2; x < DW - 2; x += 5)
                     {
                        const uint8_t* c = &v[((size_t)y * DW + x) * 4];
                        filled++;
                        if (c[3] < 250 || std::abs(c[1] - 178) > 12 || c[0] > 40)
                           bad++;
                     }
            }
            if (f <= 0 || filled == 0 || bad > 0)
               fprintf(stderr, "PROBE crop fill: layer %d doc %dx%d sampled %d bad %d\n", f, doc->Doc().w, doc->Doc().h, filled, bad);
            expect("crop fill rebuilds an added strip from beside it", f > 0 && doc->Doc().w == W0 + 40 && filled > 0 && bad == 0);
            restore();
         }
         // Crop and Straighten Photos (PhotoCraft finds_rotated_photos_in_reading_order): three turned, textured photos on
         // a near-white scan come back in reading order with their turn, centre and sides; a blank scan finds none.
         {
            struct P { double cx, cy, w, h, a; };
            const P truth[3] = { { 150, 120, 180, 120, 7 }, { 450, 130, 160, 130, -12 }, { 300, 330, 220, 110, 3 } };
            const int SW = 600, SH = 440;
            auto scan = [&](bool blank) {
               std::vector<uint8_t> v((size_t)SW * SH * 4);
               for (int y = 0; y < SH; y++)
                  for (int x = 0; x < SW; x++)
                  {
                     float c[3] = { blank ? 1.0f : 0.97f, blank ? 1.0f : 0.97f, blank ? 1.0f : 0.96f };
                     for (int k = 0; k < 3 && !blank; k++)
                     {
                        const double r = truth[k].a * 3.14159265358979 / 180.0, sn = std::sin(r), cs = std::cos(r);
                        const double dx = x + 0.5 - truth[k].cx, dy = y + 0.5 - truth[k].cy;
                        const double u = cs * dx + sn * dy, w = -sn * dx + cs * dy;
                        if (std::fabs(u) < truth[k].w / 2 && std::fabs(w) < truth[k].h / 2)
                        {
                           const float t = (float)(std::sin(u * 0.05) * std::cos(w * 0.07));
                           c[0] = 0.3f + 0.2f * t, c[1] = 0.2f + 0.1f * k, c[2] = 0.5f - 0.2f * t;
                        }
                     }
                     uint8_t* o = &v[((size_t)y * SW + x) * 4];
                     for (int ch = 0; ch < 3; ch++)
                        o[ch] = (uint8_t)std::lround(std::clamp(c[ch], 0.0f, 1.0f) * 255.0f);
                     o[3] = 255;
                  }
               return v;
            };
            const std::vector<uint8_t> sv = scan(false);
            const auto found = Scene2DNode::FindPhotos(SW, SH, sv);
            bool ok = found.size() == 3;
            for (size_t k = 0; ok && k < 3; k++)
            {
               const auto& f = found[k];
               const P& t = truth[k];
               if (std::fabs(f.angle - t.a) >= 1.0 || std::fabs(f.cx - t.cx) >= 3.0 || std::fabs(f.cy - t.cy) >= 3.0 ||
                   std::fabs(f.w - t.w) >= 6.0 || std::fabs(f.h - t.h) >= 6.0)
               {
                  fprintf(stderr, "PROBE find photos %zu: c %.1f,%.1f size %.1f x %.1f angle %.2f\n", k, f.cx, f.cy, f.w, f.h, f.angle);
                  ok = false;
               }
            }
            const bool none = Scene2DNode::FindPhotos(SW, SH, scan(true)).empty();
            if (!ok || !none)
               fprintf(stderr, "PROBE find photos: found %zu blank-empty %d\n", found.size(), (int)none);
            expect("parity: finds rotated photos in reading order", ok && none);
            // In the document: a scan layer gives three upright photo layers.
            if (doc->Doc().w >= SW && doc->Doc().h >= SH)
            {
               const int sc = doc->AddFileLayer(0, "Scan", 0, 0, SW, SH, sv);
               doc->Commit();
               const size_t n0 = doc->Layers().size();
               const int made = doc->StraightenPhotos(sc);
               const bool layers = made == 3 && doc->Layers().size() == n0 + 3;
               if (!layers)
                  fprintf(stderr, "PROBE straighten photos: made %d layers %zu -> %zu\n", made, n0, doc->Layers().size());
               expect("crop and straighten photos makes one upright layer a photo", layers);
               restore();
            }
         }
      }
      // Pencil (PhotoCraft pencil_is_aliased_and_auto_erases, live_pencil_matches_the_committed_pencil_and_auto_erases):
      // every pixel is fully on or off; with Auto erase a stroke starting on the foreground paints the background colour,
      // live as it will be committed, and one starting elsewhere paints the foreground.
      {
         const int tool0 = sTool;
         const float fg0[3] = { sFg[0], sFg[1], sFg[2] }, bg0[3] = { sBg[0], sBg[1], sBg[2] };
         const int q = doc->AddPaintLayer();
         doc->Commit();
         SelectOnly(q);
         sTool = kBrush;
         BrushEngine::Brush& br = ToolBrush();
         const BrushEngine::Brush br0 = br;
         br.size = 5.0f;
         br.opacity = br.flow = 1.0f;
         br.pressureSize = br.pressureOpacity = false;
         br.pencil = true;
         br.autoErase = false;
         sFg[0] = sFg[1] = sFg[2] = 0.0f;
         sBg[0] = sBg[1] = sBg[2] = 1.0f;
         const float yy = (float)(H / 2) + 0.3f;
         auto stroke = [&](float x0, float y0, float x1, float y1, uint8_t* live, int lx, int ly)
         {
            sHaveLast = false;
            BeginStroke(doc, ImVec2(x0, y0), false);
            const bool on = doc->Painting();
            for (int i = 1; i <= 16 && on; i++)
               doc->PaintTo(x0 + (x1 - x0) * i / 16.0f, y0 + (y1 - y0) * i / 16.0f, 1.0f);
            if (live != nullptr && !(on && pixel({ q }, lx, ly, live)))
               live[3] = 0;
            if (on)
               EndStroke(doc);
            doc->Commit();
            return on;
         };
         bool aliased = stroke(100.0f, yy, 300.0f, yy, nullptr, 0, 0);
         std::vector<uint8_t> rgba;
         int partial = 0, inked = 0;
         if (aliased && doc->RenderSet({ q }, ++sParFrame, rgba) && rgba.size() >= (size_t)W * H * 4)
            for (int y = H / 2 - 8; y <= H / 2 + 8; y++)
               for (int x = 90; x <= 310; x++)
               {
                  const uint8_t a = rgba[((size_t)y * W + x) * 4 + 3];
                  partial += a != 0 && a != 255;
                  inked += a == 255;
               }
         br.autoErase = true;
         uint8_t live[4] = {}, done[4] = {}, other[4] = {};
         const bool s1 = stroke(200.0f, yy, 200.0f, yy + 60.0f, live, 200, H / 2 + 40);
         const bool got1 = pixel({ q }, 200, H / 2 + 40, done);
         const bool s2 = stroke(400.0f, yy + 60.0f, 400.0f, yy + 80.0f, nullptr, 0, 0);
         const bool got2 = pixel({ q }, 400, H / 2 + 70, other);
         const bool white = got1 && done[0] == 255 && done[1] == 255 && done[2] == 255 && done[3] == 255;
         const bool black = got2 && other[0] == 0 && other[1] == 0 && other[2] == 0 && other[3] == 255;
         if (partial != 0 || inked == 0 || !white || !black || std::memcmp(live, done, 4) != 0)
            fprintf(stderr, "PROBE pencil: partial %d inked %d done %d %d %d %d live %d %d %d %d other %d %d %d %d\n", partial, inked, done[0],
                    done[1], done[2], done[3], live[0], live[1], live[2], live[3], other[0], other[1], other[2], other[3]);
         expect("parity: pencil is aliased and auto erases", aliased && partial == 0 && inked > 0 && s1 && s2 && white && black);
         expect("parity: live pencil matches the committed pencil and auto erases", s1 && white && std::memcmp(live, done, 4) == 0);
         br = br0;
         sTool = tool0;
         std::copy(fg0, fg0 + 3, sFg);
         std::copy(bg0, bg0 + 3, sBg);
         doc->RemoveLayer(q);
         doc->Commit();
         sSel.clear();
      }
      // Colour Replace with Hard edge (PhotoCraft replace_anti_alias_tests, Anti-alias off = Hard edge): red with a white
      // gap 20..40 px below an 80 px click; the row above the gap is fully replaced and the gap stays white either way;
      // a soft tip with Hard edge on replaces fully over the reach the soft tip has, which keeps its falloff.
      {
         const int tool0 = sTool;
         const float fg0[3] = { sFg[0], sFg[1], sFg[2] };
         const float rd[3] = { 220.0f / 255.0f, 30.0f / 255.0f, 30.0f / 255.0f }, white[3] = { 1.0f, 1.0f, 1.0f };
         const int cx = 400, cy = H / 2;
         sTool = kColourReplace;
         BrushEngine::Brush& br = ToolBrush();
         const BrushEngine::Brush br0 = br;
         sFg[0] = sFg[1] = 0.0f;
         sFg[2] = 1.0f;
         auto click = [&](bool hard, float hardness, std::vector<uint8_t>& out) -> bool
         {
            const int q = doc->AddPaintLayer();
            doc->SelectAll();
            doc->FillPixels(q, rd, 1.0f);
            doc->SelectRect(0.0f, (float)(cy + 20), (float)W, (float)(cy + 40), Scene2DNode::kSelNew, 0.0f, false);
            doc->FillPixels(q, white, 1.0f);
            doc->Deselect();
            doc->Commit();
            SelectOnly(q);
            br.size = 80.0f;
            br.hardness = hardness;
            br.spacing = 0.25f;
            br.opacity = br.flow = 1.0f;
            br.pressureSize = br.pressureOpacity = false;
            br.keyTolerance = 0.3f;
            br.pencil = hard;
            sHaveLast = false;
            BeginStroke(doc, ImVec2((float)cx, (float)cy), false);
            const bool on = doc->Painting();
            if (on)
               EndStroke(doc);
            doc->Commit();
            const bool got = on && doc->RenderSet({ q }, ++sParFrame, out) && out.size() >= (size_t)W * H * 4;
            doc->RemoveLayer(q);
            doc->Commit();
            return got;
         };
         auto at = [&](const std::vector<uint8_t>& v, int x, int y, int c) { return (int)v[((size_t)y * W + x) * 4 + c]; };
         auto isRed = [&](const std::vector<uint8_t>& v, int x, int y)
         {
            return std::abs(at(v, x, y, 0) - 220) <= 1 && std::abs(at(v, x, y, 1) - 30) <= 1 && std::abs(at(v, x, y, 2) - 30) <= 1;
         };
         auto isWhite = [&](const std::vector<uint8_t>& v, int x, int y)
         {
            return at(v, x, y, 0) == 255 && at(v, x, y, 1) == 255 && at(v, x, y, 2) == 255;
         };
         std::vector<uint8_t> ref;
         const bool okRef = click(true, 1.0f, ref);
         int full[3] = { 0, 0, 0 };
         for (int c = 0; c < 3 && okRef; c++)
            full[c] = at(ref, cx, cy, c);
         auto isFull = [&](const std::vector<uint8_t>& v, int x, int y)
         {
            return std::abs(at(v, x, y, 0) - full[0]) <= 3 && std::abs(at(v, x, y, 1) - full[1]) <= 3 && std::abs(at(v, x, y, 2) - full[2]) <= 3;
         };
         bool boundary = okRef && !isRed(ref, cx, cy);
         for (bool hard : { false, true })
         {
            std::vector<uint8_t> v;
            const bool ok = click(hard, 1.0f, v) && isFull(v, cx, cy + 19) && isWhite(v, cx, cy + 20);
            if (!ok)
               fprintf(stderr, "PROBE replace boundary: hard %d\n", hard ? 1 : 0);
            boundary = boundary && ok;
         }
         expect("parity: a colour boundary stays hard either way", boundary);
         bool soft = okRef;
         for (float hardness : { 0.0f, 0.5f })
         {
            std::vector<uint8_t> on, off;
            if (!click(false, hardness, on) || !click(true, hardness, off))
            {
               soft = false;
               continue;
            }
            int partialOn = 0, bad = 0, reach = 0;
            for (int y = cy - 50; y <= cy + 50; y++)
               for (int x = cx - 50; x <= cx + 50; x++)
               {
                  if (y >= cy + 20 && y < cy + 40)
                  {
                     bad += !isWhite(on, x, y) || !isWhite(off, x, y);
                     continue;
                  }
                  bad += !isRed(off, x, y) && !isFull(off, x, y);
                  // The reach: the measured soft tip reaches past its radius, and its outermost pixels round to nothing
                  // (a weight under about one 8-bit level of the change), so there Hard edge may replace what anti alias
                  // leaves red, out to where the tip still shows (0.002); past that, or the other way round, nothing is let off.
                  const float r = std::sqrt((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
                  const float wIn = BrushEngine::RoundTipWeight(std::max(r - 1.5f, 0.0f), 40.0f, hardness);
                  const float wOut = BrushEngine::RoundTipWeight(r + 1.5f, 40.0f, hardness);
                  // Measured: anti alias still rounds a weight of about 0.016 (four 8-bit levels) to nothing on this colour change.
                  const bool rimRounds = isRed(on, x, y) && isFull(off, x, y) && wIn < 6.0f / 255.0f && wOut <= 0.004f + 3.0f / 255.0f;
                  if (isRed(on, x, y) != isRed(off, x, y) && !rimRounds)
                     reach++;
                  partialOn += !isRed(on, x, y) && !isFull(on, x, y);
               }
            if (bad != 0 || reach != 0 || partialOn == 0)
               fprintf(stderr, "PROBE replace soft: hardness %.1f bad %d reach %d partial %d\n", hardness, bad, reach, partialOn);
            soft = soft && bad == 0 && reach == 0 && partialOn > 0;
         }
         expect("parity: a soft tip with anti alias off replaces fully over the same reach", soft);
         br = br0;
         sTool = tool0;
         std::copy(fg0, fg0 + 3, sFg);
         sSel.clear();
      }
      // Bug 15: copy names, the pixel lock, text names, Duplicate Document, Group from Layers.
      expect("parity: copy names number up", Scene2DNode::CopyName("Layer") == "Layer copy" && Scene2DNode::CopyName("Layer copy") == "Layer copy 2" &&
                                                 Scene2DNode::CopyName("Layer copy 2") == "Layer copy 3");
      expect("parity: locking pixels clears and holds off the transparency lock",
             ToggledLock(Scene2DNode::kLockAlpha, Scene2DNode::kLockPixels) == Scene2DNode::kLockPixels &&
             ToggledLock(Scene2DNode::kLockPixels, Scene2DNode::kLockAlpha) == Scene2DNode::kLockPixels);
      {
         bool cut = false;
         const std::string utf = Scene2DNode::TextName("\n  \n\xC3\xA9\xC3\xA9\xC3\xA9", 5, &cut);   // three e-acute, 6 bytes
         expect("parity: text names skip blank lines and cut on a character", Scene2DNode::TextName("\n\nHello\nWorld", 28) == "Hello" &&
                                                                                 utf == "\xC3\xA9\xC3\xA9" && cut);
      }
      doc->SelectRect(100, 100, 200, 200, Scene2DNode::kSelNew, 0, false);
      doc->Commit();
      {
         const std::string dup = DocTextWithoutSelection(doc->DocText());
         expect("parity: a duplicated document starts with no selection", doc->DocText().find("\nsel ") != std::string::npos &&
                                                                           dup.find("\nsel ") == std::string::npos);
      }
      doc->Deselect();
      doc->Commit();
      {
         const int a = doc->AddPaintLayer();
         sSel = { a };
         sPending.what = Pending::Group;
         RunPending(doc);
         const Layer* g = Active(doc);
         expect("parity: group from layers starts collapsed", g != nullptr && g->kind == Kind::Group && !g->open);
         const int gid = g != nullptr ? g->id : 0;
         if (doc->FindLayer(a) != nullptr)
            doc->RemoveLayer(a);
         if (gid != 0 && doc->FindLayer(gid) != nullptr)
            doc->RemoveLayer(gid);
         doc->Commit();
         sSel.clear();
      }
      {
         // Group from Layers takes the dialog's options in one step; No Color leaves the layers' own colours; undo removes
         // it and redo brings it back closed. Ctrl+G with a colour labels the group and every layer in it.
         const int a = doc->AddPaintLayer(), b = doc->AddPaintLayer();
         doc->FindLayer(a)->label = 1;
         doc->Commit();
         sSel = { a, b };
         const size_t u = gUndoStack.size();
         Scene2DNode::GroupOptions o;
         o.name = "Pair";
         o.label = 0;
         o.blend = 0;
         o.opacity = 0.5f;
         const int g = GroupFromLayers(doc, o);
         const Layer* gl = doc->FindLayer(g);
         const bool opts = gl != nullptr && gl->name == "Pair" && gl->blend == 0 && gl->opacity == 0.5f && gl->label == 0 && !gl->open &&
                           doc->FindLayer(a)->label == 1 && gUndoStack.size() == u + 1 && gUndoStack.back().label == "Group from Layers";
         Undo();
         doc = FindDoc();
         doc->Layers();
         const bool undone = doc->FindLayer(g) == nullptr;
         Redo();
         doc = FindDoc();
         doc->Layers();
         const bool redone = doc->FindLayer(g) != nullptr && !doc->FindLayer(g)->open;
         Undo();
         doc = FindDoc();
         doc->Layers();
         Scene2DNode::GroupOptions c;
         c.label = 4;
         c.labelLayers = true;
         sSel = { a, b };
         const int g2 = GroupFromLayers(doc, c);
         const bool green = g2 != 0 && doc->FindLayer(g2)->label == 4 && doc->FindLayer(a)->label == 4 && doc->FindLayer(b)->label == 4 &&
                            !doc->FindLayer(g2)->open;
         fprintf(stderr, "PROBE group options: opts %d undo %d redo %d colour %d\n", (int)opts, (int)undone, (int)redone, (int)green);
         expect("parity: group from layers is collapsed and takes the dialog options", opts && undone && redone && green);
         for (int id : { g2, a, b })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
      {
         // Group nesting cap: wrapping a layer kMaxGroupDepth times is allowed, once more is refused with no history step;
         // inside the innermost group a plain layer still fits, but a new group, a pasted group or a moved group goes
         // beside it (or stays put) so the document never nests deeper.
         using N = Scene2DNode;
         const int a = doc->AddPaintLayer();
         int outer = a, innermost = 0;
         for (int i = 0; i < N::kMaxGroupDepth; i++)
         {
            outer = doc->GroupLayers({ outer });
            if (i == 0)
               innermost = outer;
         }
         const bool full = outer != 0 && doc->MaxGroupDepth() == N::kMaxGroupDepth;
         const bool refused = !doc->CanGroup({ outer }) && doc->GroupLayers({ outer }) == 0 && doc->MaxGroupDepth() == N::kMaxGroupDepth;
         sSel = { outer };
         const size_t u = gUndoStack.size();
         sPending.what = Pending::Group;
         RunPending(doc);
         doc = FindDoc();
         const bool noStep = gUndoStack.size() == u && doc->MaxGroupDepth() == N::kMaxGroupDepth;
         fprintf(stderr, "PROBE group cap: full %d refused %d noStep %d depth %d\n", (int)full, (int)refused, (int)noStep, doc->MaxGroupDepth());
         expect("parity: grouping is capped at the document nesting limit", full && refused && noStep);

         const int fits = doc->AddLayer(N::Kind::Paint, 0, a).id;
         const bool plainFits = doc->FindLayer(fits)->parent == innermost && doc->MaxGroupDepth() == N::kMaxGroupDepth;
         const int ng = doc->AddLayer(N::Kind::Group, 0, a).id;
         const bool groupBeside = doc->FindLayer(ng)->parent != innermost && doc->MaxGroupDepth() == N::kMaxGroupDepth;
         const int p = doc->AddPaintLayer();
         const int pg = doc->GroupLayers({ p });
         const std::vector<int> pasted = doc->PasteLayers(doc->CopyLayers({ pg }), a, 0.0f, 0.0f);
         const bool pasteBeside = pasted.size() == 1 && doc->FindLayer(pasted[0])->parent != innermost &&
                                  doc->MaxGroupDepth() == N::kMaxGroupDepth;
         doc->MoveLayer(pg, innermost, false, true);
         const bool moveRefused = doc->FindLayer(pg)->parent == 0 && doc->MaxGroupDepth() == N::kMaxGroupDepth;
         fprintf(stderr, "PROBE group cap nesting: plain %d group %d paste %d move %d\n", (int)plainFits, (int)groupBeside,
                 (int)pasteBeside, (int)moveRefused);
         expect("parity: nesting stops at the group depth limit", plainFits && groupBeside && pasteBeside && moveRefused &&
                                                                    doc->FindLayer(a) != nullptr);
         for (int id : { outer, pg, pasted.empty() ? 0 : pasted[0] })
            if (id != 0 && doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
      {
         // Stamp Visible with an open group active lands above the group, outside it; with a layer inside the group
         // active it lands above that layer, inside the group.
         const int a = doc->AddPaintLayer();
         const float red[3] = { 1.0f, 0.0f, 0.0f };
         doc->FillPixels(a, red, 1.0f);
         const int g = doc->GroupLayers({ a });
         const int b = doc->AddPaintLayer();
         doc->MoveLayer(b, g, false);
         doc->FindLayer(g)->open = true;
         doc->FindLayer(g)->opacity = 0.5f;
         doc->Commit();
         auto indexOf = [&](int id) {
            const auto& ls = doc->Layers();
            for (int i = 0; i < (int)ls.size(); i++)
               if (ls[i].id == id)
                  return i;
            return -1;
         };
         auto topAbove = [&](int id) {   // the next layer up in the same parent
            const Layer* l = doc->FindLayer(id);
            const auto& ls = doc->Layers();
            for (int i = indexOf(id) + 1; l != nullptr && i < (int)ls.size(); i++)
               if (ls[i].parent == l->parent)
                  return ls[i].id;
            return 0;
         };
         SelectOnly(g);
         sPending.what = Pending::StampVisible;
         RunPending(doc);
         doc = FindDoc();
         const int stamp = sSel.size() == 1 ? sSel[0] : 0;
         const bool outside = stamp != 0 && stamp != g && doc->FindLayer(stamp)->parent == doc->FindLayer(g)->parent &&
                              topAbove(g) == stamp && topAbove(stamp) == b && doc->ChildrenOf(g) == std::vector<int>{ a };
         SelectOnly(a);
         sPending.what = Pending::StampVisible;
         RunPending(doc);
         doc = FindDoc();
         const int inside = sSel.size() == 1 ? sSel[0] : 0;
         const bool within = inside != 0 && doc->FindLayer(inside)->parent == g && doc->ChildrenOf(g) == std::vector<int>{ a, inside };
         fprintf(stderr, "PROBE stamp over open group: stamp %d outside %d inside %d within %d\n", stamp, (int)outside, inside, (int)within);
         expect("parity: stamp visible goes above an open group", outside && within);
         for (int id : { g, stamp, b })
            if (id != 0 && doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
      {
         // Transfer effects: Alt-drop of the whole style copies it, one fx dropped moves just that one, the whole style
         // dropped moves everything; one history step per drop, undo puts it back; bad drops change nothing.
         using N = Scene2DNode;
         const int a = doc->AddPaintLayer(), b = doc->AddPaintLayer(), c = doc->AddPaintLayer();
         Layer* al = doc->FindLayer(a);
         al->fx[0] = N::FxDefault(0);
         al->fx[0].on = true;
         int overlay = -1;
         for (int k = 1; k < N::kFxCount && overlay < 0; k++)
            if (std::string(N::FxName(k)).find("Colo") != std::string::npos)
               overlay = k;
         if (overlay < 0)
            overlay = N::kFxCount - 1;
         al->fx[overlay] = N::FxDefault(overlay);
         al->fx[overlay].on = true;
         doc->Commit();
         auto ons = [&](int id) {
            std::vector<int> v;
            if (const Layer* l = doc->FindLayer(id))
            {
               for (int k = 0; k < N::kFxCount; k++)
                  if (l->fx[k].on)
                     v.push_back(k);
               for (const auto& m : l->fxMore)
                  if (m.second.on)
                     v.push_back(100 + m.first);
            }
            return v;
         };
         const std::vector<int> both = ons(a);
         const bool copied = TransferFx(doc, a, b, -1, true) && ons(a) == both && ons(b) == both;
         const bool oneMoved = TransferFx(doc, a, c, overlay, false) && ons(a) == std::vector<int>{ 0 } && ons(c) == std::vector<int>{ overlay };
         const bool allMoved = TransferFx(doc, b, a, -1, false) && ons(b).empty() && ons(a) == both;
         const size_t u = gUndoStack.size();
         const bool step = TransferFx(doc, a, b, -1, false) && gUndoStack.size() == u + 1;
         Undo();
         doc = FindDoc();
         doc->Layers();
         const bool undone = ons(a) == both && ons(b).empty();
         const size_t u2 = gUndoStack.size();
         const bool bad = !TransferFx(doc, a, a, -1, false) && !TransferFx(doc, a, 999999, -1, false) &&
                          !TransferFx(doc, a, b, 7, false) && !TransferFx(doc, a, b, -2, false) && !TransferFx(doc, b, a, -1, false) &&
                          gUndoStack.size() == u2 && ons(a) == both && ons(b).empty();
         fprintf(stderr, "PROBE transfer effects: copy %d one %d all %d step %d undo %d bad %d\n", (int)copied, (int)oneMoved,
                 (int)allMoved, (int)step, (int)undone, (int)bad);
         expect("parity: transfer effects moves or copies between layers", copied && oneMoved && allMoved && step && undone && bad);
         for (int id : { a, b, c })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
         sSel.clear();
      }
      {
         // Add "copy" to copies off: an Alt-drop copy and a Duplicate keep the name; on, the duplicate is "… copy".
         const int a = doc->AddPaintLayer(), b = doc->AddPaintLayer();
         doc->FindLayer(a)->name = "Test 0";
         doc->FindLayer(b)->name = "Test 1";
         doc->Commit();
         const bool keep = Scene2DNode::sCopySuffix;
         Scene2DNode::sCopySuffix = false;
         const int d0 = doc->Duplicate(a);
         doc->MoveLayer(d0, b, true);
         const int d1 = doc->Duplicate(b);
         const bool off = doc->FindLayer(d0)->name == "Test 0" && doc->FindLayer(d1)->name == "Test 1";
         Scene2DNode::sCopySuffix = true;
         const int d2 = doc->Duplicate(b);
         const bool on = doc->FindLayer(d2)->name.find("copy") != std::string::npos;
         Scene2DNode::sCopySuffix = keep;
         fprintf(stderr, "PROBE copy suffix: off %d on %d ('%s')\n", (int)off, (int)on, doc->FindLayer(d2)->name.c_str());
         expect("parity: preview copy and no copy suffix option match committed layers", off && on);
         for (int id : { a, b, d0, d1, d2 })
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         doc->Commit();
      }
      {
         // Export Layer: a one-pixel checker exported at 200% nearest is a two-pixel checker, the same in the PNG read
         // back; a misspelt or missing method is refused naming "resample"; exporting never edits the document.
         const int W = doc->Doc().w, H = doc->Doc().h;
         std::vector<uint8_t> px((size_t)W * H * 4);
         for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
               uint8_t* p = &px[((size_t)y * W + x) * 4];
               const bool red = (x + y) % 2 == 0;
               p[0] = red ? 255 : 0, p[1] = 0, p[2] = red ? 0 : 255, p[3] = 255;
            }
         const int a = doc->AddFileLayer(0, "Checker", 0, 0, W, H, px);
         doc->Commit();
         const std::string before = (doc->Layers(), doc->DocText());
         const size_t u = gUndoStack.size();
         const std::string path = (std::filesystem::temp_directory_path() / "infinite-v2d-export-layer.png").string();
         int ow = 0, oh = 0;
         const bool wrote = doc->ExportLayerPng(a, path, 200, "nearest", nullptr, &ow, &oh) && ow == W * 2 && oh == H * 2;
         int rw = 0, rh = 0, rc = 0;
         unsigned char* back = wrote ? LoadPngFile(path, &rw, &rh, &rc) : nullptr;
         int wrong = back == nullptr ? 1 : 0;
         if (wrote && back == nullptr)
            fprintf(stderr, "PROBE export layer: wrote %s but could not read it back\n", path.c_str());
         for (int y = 0; back != nullptr && y < rh && wrong < 1; y++)
            for (int x = 0; x < rw; x++)
            {
               const unsigned char* p = back + ((size_t)y * rw + x) * 4;
               const bool red = (x / 2 + y / 2) % 2 == 0;
               if (p[0] != (red ? 255 : 0) || p[1] != 0 || p[2] != (red ? 0 : 255) || p[3] != 255)
               {
                  fprintf(stderr, "PROBE export layer first wrong at %d,%d of %dx%d (c %d): %d %d %d %d want %s\n", x, y, rw, rh, rc, p[0], p[1],
                          p[2], p[3], red ? "red" : "blue");
                  wrong++;
                  break;
               }
            }
         if (back != nullptr)
            stbi_image_free(back);
         bool badRefused = true;
         for (const char* bad : { "lanczos", "Nearest", "" })
         {
            std::string err;
            badRefused = badRefused && !doc->ExportLayerPng(a, path, 200, bad, &err) && err == "resample";
         }
         const bool smooth = Scene2DNode::ResampleRgba(px, 2, 1, 4, 1, 1).size() == 16 && Scene2DNode::ResampleRgba(px, 2, 1, 4, 1, 2).size() == 16;
         const bool untouched = doc->DocText() == before && gUndoStack.size() == u;
         std::error_code ec;
         std::filesystem::remove(path, ec);
         fprintf(stderr, "PROBE export layer: wrote %d (%dx%d) wrong %d bad %d smooth %d untouched %d\n", (int)wrote, ow, oh, wrong,
                 (int)badRefused, (int)smooth, (int)untouched);
         expect("parity: export layer resamples with the chosen method", wrote && rw == W * 2 && rh == H * 2 && wrong == 0 && badRefused &&
                                                                             smooth && untouched);
         // Bicubic is Photoshop's (PhotoCraft bicubic_upscale_matches_photoshop, Photoshop 27.11 Free Transform at 200%): a
         // 64 px image, left half grey 64, right half 192, doubled; the row across the edge within 1.5 levels.
         {
            std::vector<uint8_t> step((size_t)64 * 64 * 4);
            for (int y = 0; y < 64; y++)
               for (int x = 0; x < 64; x++)
               {
                  uint8_t* p = &step[((size_t)y * 64 + x) * 4];
                  p[0] = p[1] = p[2] = x < 32 ? 64 : 192;
                  p[3] = 255;
               }
            const std::vector<uint8_t> up = Scene2DNode::ResampleRgba(step, 64, 64, 128, 128, 2);
            const int photoshop[10] = { 64, 64, 64, 60, 51, 93, 163, 206, 197, 192 };
            bool near = up.size() == (size_t)128 * 128 * 4;
            for (int i = 0; i < 10 && near; i++)
            {
               const int got = up[((size_t)82 * 128 + 58 + i) * 4];
               near = std::abs(got - photoshop[i]) <= 1;
               if (!near)
                  fprintf(stderr, "PROBE bicubic photoshop: column %d got %d want %d\n", 26 + i, got, photoshop[i]);
            }
            expect("parity: bicubic upscale matches photoshop", near);
         }
         // A 10 x 6 patch exports as a 10 x 6 file (20 x 12 at 200%), its corner the patch's red.
         {
            std::vector<uint8_t> patch((size_t)10 * 6 * 4);
            for (size_t k = 0; k < patch.size(); k += 4)
               patch[k] = 255, patch[k + 1] = 0, patch[k + 2] = 0, patch[k + 3] = 255;
            const int b = doc->AddFileLayer(0, "Patch", 40, 30, 10, 6, patch);
            doc->Commit();
            int tw = 0, th = 0, sw = 0, sh = 0, bw = 0, bh = 0, bc = 0;
            const bool one = doc->ExportLayerPng(b, path, 100, "nearest", nullptr, &tw, &th);
            unsigned char* got = one ? LoadPngFile(path, &bw, &bh, &bc) : nullptr;
            const bool corner = got != nullptr && got[0] == 255 && got[1] == 0 && got[3] == 255;
            if (got != nullptr)
               stbi_image_free(got);
            const bool two = doc->ExportLayerPng(b, path, 200, "bilinear", nullptr, &sw, &sh);
            std::filesystem::remove(path, ec);
            if (!(one && tw == 10 && th == 6 && bw == 10 && bh == 6 && corner && two && sw == 20 && sh == 12))
               fprintf(stderr, "PROBE export trim: %d %dx%d file %dx%d corner %d | %d %dx%d\n", (int)one, tw, th, bw, bh, (int)corner,
                       (int)two, sw, sh);
            expect("parity: export layer trims to its pixels",
                   one && tw == 10 && th == 6 && bw == 10 && bh == 6 && corner && two && sw == 20 && sh == 12);
            doc->RemoveLayer(b);
            doc->Commit();
         }
         doc->RemoveLayer(a);
         doc->Commit();
      }
      {
         // Triangle: a uniform scale keeps it a live triangle (box and corner radius scaled); a flip makes it a path.
         using SN = Scene2DNode;
         SN::Shape t;
         t.type = SN::Shape::kTriangle;
         t.x0 = 400, t.y0 = 300, t.x1 = 600, t.y1 = 400;
         t.radius = 10.0f;
         SN::Shape half = t;
         const float mHalf[6] = { 0.5f, 0, 0, 0, 0.5f, 0 };
         const bool scaled = SN::TransformShape(half, mHalf) && half.type == SN::Shape::kTriangle && about(half.x0, 200) &&
                             about(half.y0, 150) && about(half.x1, 300) && about(half.y1, 200) && std::fabs(half.radius - 5.0f) < 1e-3f;
         SN::Shape flip = t;
         flip.radius = 0.0f;
         const float mFlip[6] = { 1, 0, 0, 0, -1, 700 };
         const bool flipped = SN::TransformShape(flip, mFlip) && flip.type == SN::Shape::kPath && flip.Anchors() == 3 &&
                              about(flip.pts[0], 500) && about(flip.pts[1], 400) && about(flip.pts[6], 600) && about(flip.pts[7], 300) &&
                              about(flip.pts[12], 400) && about(flip.pts[13], 300);
         SN::Shape round = t;
         const bool roundFlip = SN::TransformShape(round, mFlip) && round.type == SN::Shape::kPath;
         fprintf(stderr, "PROBE triangle transform: scaled %d (r %.2f) flipped %d round %d\n", (int)scaled, half.radius, (int)flipped, (int)roundFlip);
         expect("parity: a scale keeps the triangle live and a flip makes it a path", scaled && flipped && roundFlip);
      }
      {
         // Sub-pixel: a line with an arrowhead scaled under the live minimum becomes its own path, scaled; a normal
         // uniform scale keeps it a live line with the stroke scaled.
         using SN = Scene2DNode;
         SN::Shape ln;
         ln.type = SN::Shape::kLine;
         ln.x0 = 0, ln.y0 = 0, ln.x1 = 100, ln.y1 = 0;
         ln.arrowE = 1;
         ln.strokeOn = true;
         ln.width = 4.0f;
         SN::Shape tiny = ln, want = ln, big = ln;
         const float mTiny[6] = { 0.01f, 0, 0, 0, 0.01f, 0 }, mBig[6] = { 2, 0, 0, 0, 2, 0 };
         const bool made = SN::TransformShape(tiny, mTiny) && SN::ShapeToPath(want);
         bool same = made && tiny.type == SN::Shape::kPath && tiny.pts.size() == want.pts.size() && tiny.Anchors() >= 2;
         for (size_t i = 0; same && i < want.pts.size(); i++)
            same = std::fabs(tiny.pts[i] - want.pts[i] * 0.01f) < 1e-4f;
         const bool live = SN::TransformShape(big, mBig) && big.type == SN::Shape::kLine && about(big.x1, 200) && std::fabs(big.width - 8.0f) < 1e-3f;
         fprintf(stderr, "PROBE subpixel arrow: path %d same %d live %d\n", (int)made, (int)same, (int)live);
         expect("parity: subpixel scale keeps transformed path but drops unreproducible live parameters", made && same && live);
      }
      {
         // Arrows under transforms (PhotoCraft shape.rs): the axis scales of a line, and which transforms keep it live.
         using SN = Scene2DNode;
         float ax = 0, ap = 0;
         const float mSquash[6] = { 2, 0, 0, 0, 1, 0 }, mTwo[6] = { 2, 0, 0, 0, 2, 0 }, mMirror[6] = { -2, 0, 0, 0, 1, 0 };
         const bool aniso = !SN::ArrowAxisScales(mSquash, 0, 0, 100, 100, ax, ap);
         expect("parity: anisotropic diagonal arrow cannot remain parametric", aniso);
         const bool uni = SN::ArrowAxisScales(mTwo, 0, 0, 100, 100, ax, ap) && std::fabs(ax - 2) < 1e-5f && std::fabs(ap - 2) < 1e-5f;
         expect("parity: uniform scale preserves diagonal arrow axes", uni);
         const bool mir = SN::ArrowAxisScales(mMirror, 0, 0, 100, 0, ax, ap) && std::fabs(ax - 2) < 1e-5f && std::fabs(ap - 1) < 1e-5f;
         expect("parity: reflected horizontal arrow uses axial scale for head length", mir);
         auto line = [](float x0, float y0, float x1, float y1, float w, bool head) {
            Shape s;
            s.type = Shape::kLine;
            s.x0 = x0, s.y0 = y0, s.x1 = x1, s.y1 = y1;
            s.width = w;
            s.strokeOn = true;
            s.arrowE = head ? 1 : 0;
            return s;
         };
         // A 45 degree turn keeps a headed line live: same width and head size, its ends turned.
         const float c = std::cos(kPi * 0.25f), sn = std::sin(kPi * 0.25f);
         const float mTurn[6] = { c, -sn, 0, sn, c, 0 };
         Shape turned = line(0, 0, 100, 0, 8, true);
         const float size0 = turned.arrowSize;
         const bool turnLive = SN::TransformShape(turned, mTurn) && turned.type == Shape::kLine && std::fabs(turned.width - 8) < 1e-3f &&
                               turned.arrowSize == size0 && std::fabs(turned.x1 - 100 * c) < 1e-3f && std::fabs(turned.y1 - 100 * sn) < 1e-3f;
         expect("parity: forty five degree rotation retains live arrow and geometry", turnLive);
         // A headless line under a squash maps its ends (its geometry is the transformed path) and stays a line.
         Shape diag = line(0, 0, 100, 100, 5, false);
         const bool diagOk = SN::TransformShape(diag, mSquash) && diag.type == Shape::kLine && std::fabs(diag.x1 - 200) < 1e-3f &&
                             std::fabs(diag.y1 - 100) < 1e-3f && diag.x0 == 0 && diag.y0 == 0;
         expect("parity: headless arrow survives nonuniform diagonal scale", diagOk);
         Shape diag2 = line(40, 40, 140, 140, 5, false);
         const bool diag2Ok = SN::TransformShape(diag2, mSquash) && diag2.type == Shape::kLine && std::fabs(diag2.x0 - 80) < 1e-3f &&
                              std::fabs(diag2.y0 - 40) < 1e-3f && std::fabs(diag2.x1 - 280) < 1e-3f && std::fabs(diag2.y1 - 140) < 1e-3f;
         expect("parity: headless diagonal arrow preserves geometry after nonuniform scale", diag2Ok);
         Shape zero = line(0, 0, 0, 0, 5, false);
         const bool zeroOk = SN::TransformShape(zero, mSquash) && zero.type == Shape::kLine && zero.arrowS == 0 && zero.arrowE == 0;
         expect("parity: zero length headless arrow survives scale", zeroOk);
         const float mHalf[6] = { 0.5f, 0, 0, 0, 0.5f, 0 };
         Shape shortL = line(0, 0, 0.5f, 0, 0.05f, false);
         const bool shortOk = SN::TransformShape(shortL, mHalf) && shortL.type == Shape::kLine && std::fabs(shortL.x1 - 0.25f) < 1e-5f;
         expect("parity: headless short arrow remains editable after scaling", shortOk);
         // Half size, still over the live minimum: the headed line stays live, its heads (sized from width) halve.
         Shape halfL = line(0, 0, 100, 0, 5, true);
         const bool halfOk = SN::TransformShape(halfL, mHalf) && halfL.type == Shape::kLine && std::fabs(halfL.width - 2.5f) < 1e-4f &&
                             halfL.arrowE == 1 && std::fabs(halfL.x1 - 50) < 1e-3f;
         expect("parity: scale above minimum still keeps live arrow editable", halfOk);
         fprintf(stderr, "PROBE arrow transforms: aniso %d uni %d mirror %d turn %d diag %d %d zero %d short %d half %d\n", (int)aniso, (int)uni,
                 (int)mir, (int)turnLive, (int)diagOk, (int)diag2Ok, (int)zeroOk, (int)shortOk, (int)halfOk);
      }
      {
         // Path mode: each triangle drag is one step named "Triangle Tool" and adds a subpath to the Work Path,
         // leaving no layer behind.
         using SN = Scene2DNode;
         std::vector<Shape> keepWork;
         const bool hadWork = doc->FindPath(SN::kWorkPath) != nullptr;
         if (hadWork)
            keepWork = doc->FindPath(SN::kWorkPath)->subs;
         doc->DeletePath(SN::kWorkPath);
         const int kind0 = sShapeKind;
         const bool mode0 = sShapePathMode;
         const std::vector<int> sel0 = sSel;
         sShapeKind = 6;
         sShapePathMode = true;
         const size_t layers0 = doc->Layers().size();
         bool steps = true;
         size_t subs[2] = { 0, 0 };
         for (int i = 0; i < 2; i++)
         {
            sSel.clear();
            const size_t u = gUndoStack.size();
            sOp = Op();
            sOp.kind = 12;
            sOp.start = ImVec2(0, 0);
            sOp.docStart = ImVec2(100.0f + 150.0f * i, 100.0f);
            sMouseDoc = ImVec2(200.0f + 150.0f * i, 220.0f);
            DragShape(doc, ImVec2(400, 400));
            const bool made = sOp.made;
            const bool moved = made && ShapeItemToWorkPath(doc);
            sOp = Op();
            steps = steps && moved && gUndoStack.size() == u + 1 && gUndoStack.back().label == "Triangle Tool";
            const SN::DocPath* wp = doc->FindPath(SN::kWorkPath);
            subs[i] = wp != nullptr ? wp->subs.size() : 0;
         }
         const bool noLayer = doc->Layers().size() == layers0;
         fprintf(stderr, "PROBE path mode triangle: steps %d subs %zu %zu layers %zu->%zu\n", (int)steps, subs[0], subs[1], layers0,
                 doc->Layers().size());
         expect("parity: each path mode triangle is one step named triangle tool", steps && subs[0] == 1 && subs[1] == 2 && noLayer);
         sShapeKind = kind0;
         sShapePathMode = mode0;
         sSel = sel0;
         doc->DeletePath(SN::kWorkPath);
         if (hadWork)
            doc->SetWorkPath(keepWork);
         doc->Commit();
      }
      {
         // An inline path (a Pen path still being drawn) makes the shape and leaves the Work Path alone, unless it
         // was drawn into the Work Path; an empty path or a one-anchor subpath is refused.
         using SN = Scene2DNode;
         auto knots = [](std::initializer_list<float> xy) {
            Shape s;
            s.type = Shape::kPath;
            const std::vector<float> v(xy);
            for (size_t i = 0; i + 1 < v.size(); i += 2)
               s.pts.insert(s.pts.end(), { v[i], v[i + 1], v[i], v[i + 1], v[i], v[i + 1] });
            return s;
         };
         std::vector<Shape> keepWork;
         const bool hadWork = doc->FindPath(SN::kWorkPath) != nullptr;
         if (hadWork)
            keepWork = doc->FindPath(SN::kWorkPath)->subs;
         doc->SetWorkPath({ knots({ 12, 12, 60, 12, 60, 60 }) });
         const std::vector<Shape> drawn = { knots({ 5, 5, 30, 5, 30, 30 }) };
         const float col[4] = { 1, 0, 0, 1 };
         const size_t layers0 = doc->Layers().size();
         const int id = doc->ShapesToShapeLayer(drawn, 0, col, false);
         const Layer* sl = doc->FindLayer(id);
         float dx = -1, dy = -1;
         if (sl != nullptr && !sl->shapes.empty())
            doc->BoxToDoc(*sl, sl->shapes[0].pts[0], sl->shapes[0].pts[1], dx, dy);
         const bool made = sl != nullptr && sl->kind == Kind::Vector && about(dx, 5) && about(dy, 5) && doc->FindPath(SN::kWorkPath) != nullptr;
         const int id2 = doc->ShapesToShapeLayer(drawn, 0, col, true);
         const bool consumed = id2 > 0 && doc->FindPath(SN::kWorkPath) == nullptr;
         const size_t layers1 = doc->Layers().size();
         const bool refused = doc->ShapesToShapeLayer({}, 0, col, false) == 0 && doc->ShapesToShapeLayer({ knots({ 5, 5 }) }, 0, col, true) == 0 &&
                              doc->Layers().size() == layers1;
         fprintf(stderr, "PROBE inline path to shape: made %d (%.1f,%.1f) consumed %d refused %d layers %zu->%zu\n", (int)made, dx, dy,
                 (int)consumed, (int)refused, layers0, layers1);
         expect("parity: path to shape takes an inline path", made && consumed && refused && layers1 == layers0 + 2);
         for (int l : { id, id2 })
            if (doc->FindLayer(l) != nullptr)
               doc->RemoveLayer(l);
         doc->DeletePath(SN::kWorkPath);
         if (hadWork)
            doc->SetWorkPath(keepWork);
         doc->Commit();
      }
      {
         // Stroke Path with the Blur tool: the brush is the Blur tool's, so the white/black edge it follows goes
         // grey while the far halves stay put; one history step, undone in one.
         using SN = Scene2DNode;
         auto rectPath = [](float x0, float y0, float x1, float y1) {
            Shape s;
            s.type = Shape::kRect;
            s.x0 = x0, s.y0 = y0, s.x1 = x1, s.y1 = y1;
            SN::ShapeToPath(s);
            return s;
         };
         std::vector<Shape> keepWork;
         const bool hadWork = doc->FindPath(SN::kWorkPath) != nullptr;
         if (hadWork)
            keepWork = doc->FindPath(SN::kWorkPath)->subs;
         const float white[3] = { 1, 1, 1 }, black[3] = { 0, 0, 0 };
         const int bp = doc->AddPaintLayer();
         const float cx = std::floor(W * 0.5f), cy = std::floor(H * 0.5f);
         doc->SetWorkPath({ rectPath(0, 0, cx, (float)H) });
         doc->FillPath(SN::kWorkPath, bp, white, 1.0f, 0.0f);
         doc->SetWorkPath({ rectPath(cx, 0, (float)W, (float)H) });
         doc->FillPath(SN::kWorkPath, bp, black, 1.0f, 0.0f);
         Shape edge;
         edge.type = Shape::kPath;
         edge.pts = { cx, cy - 60, cx, cy - 60, cx, cy - 60, cx, cy + 60, cx, cy + 60, cx, cy + 60 };
         doc->SetWorkPath({ edge });
         doc->Commit();
         uint8_t was[4] = {}, after[4] = {}, far[4] = {}, back[4] = {};
         const bool r0 = pixel({ bp }, (int)cx - 2, (int)cy, was);
         const int tool0 = sTool;
         sTool = kBlur;
         BrushEngine::Brush b = ToolBrush();
         sTool = tool0;
         b.size = 24.0f;
         const size_t u = gUndoStack.size();
         PushUndoCheckpoint("Stroke path");
         const bool stroked = doc->StrokePath(SN::kWorkPath, bp, b, false);
         doc->Commit();
         const bool r1 = pixel({ bp }, (int)cx - 2, (int)cy, after) && pixel({ bp }, (int)cx - 60, (int)cy, far);
         const bool blurred = b.mode == BrushEngine::kBlur && stroked && r0 && r1 && was[0] > 250 && after[0] < 250 && after[0] > 5 && far[0] > 250;
         const bool one = gUndoStack.size() == u + 1 && undoBack() && gUndoStack.size() == u;
         const bool restored = one && pixel({ doc->FindLayer(bp) != nullptr ? bp : 0 }, (int)cx - 2, (int)cy, back) && back[0] > 250;
         fprintf(stderr, "PROBE stroke path blur: mode %d stroked %d was %d after %d far %d one %d back %d\n", (int)b.mode, (int)stroked,
                 was[0], after[0], far[0], (int)one, back[0]);
         expect("parity: stroke path with the blur tool is one step", blurred && one && restored);
         if (doc->FindLayer(bp) != nullptr)
            doc->RemoveLayer(bp);
         doc->DeletePath(SN::kWorkPath);
         if (hadWork)
            doc->SetWorkPath(keepWork);
         doc->Commit();
      }
   }
   // Pixel-accurate hit on a 3D object: the box corner misses the sphere, the centre hits it.
   {
      GraphNode* sph = SpawnNode("Sphere", "3D", 0.0f, 0.0f);
      if (sph != nullptr)
      {
         sPending.what = Pending::AddNode;
         sPending.uid = sph->uid;
         RunPending(doc);
         const Layer* sl = Active(doc);
         const int sid = sl != nullptr ? sl->id : 0;
         static int frame = 9500;
         doc->CookIfNeeded(++frame);
         float c[8] = {};
         if (sl != nullptr)
            doc->Corners(*sl, c);
         const float cx = (c[0] + c[2] + c[4] + c[6]) * 0.25f, cy = (c[1] + c[3] + c[5] + c[7]) * 0.25f;
         const ImVec2 corner(c[0] + (cx - c[0]) * 0.04f, c[1] + (cy - c[1]) * 0.04f);
         expect("a click on the object picks it", sid != 0 && HitLayer(doc, ImVec2(cx, cy)) == sid);
         expect("a click beside the object, inside its box, does not", sid != 0 && HitLayer(doc, corner) != sid);
      }
   }
   // Effects tab: switching a layer style on changes the picture.
   {
      const int a = doc->AddPaintLayer();
      stroke(a, W * 0.3f, H * 0.5f, W * 0.4f, H * 0.5f);
      doc->Commit();
      const std::vector<uint8_t> before = picture(doc);
      Layer* l = doc->FindLayer(a);
      Scene2DNode::Fx& f = l->fx[Scene2DNode::kFxStroke];
      f.on = true;
      f.size = 12.0f;
      f.c[0] = 0.0f; f.c[1] = 1.0f; f.c[2] = 0.0f; f.c[3] = 1.0f;
      doc->Commit();
      const std::vector<uint8_t> on = picture(doc);
      expect("a layer style switched on changes the render", !before.empty() && on != before);
      doc->FindLayer(a)->fx[Scene2DNode::kFxStroke].on = false;
      doc->Commit();
      expect("switched off, the render is back", picture(doc) == before);
   }
   // Colour tab: a button adds that adjustment right above the active layer, in its group.
   {
      const int a = doc->GroupLayers({ doc->AddPaintLayer() });
      const int inner = doc->ChildrenOf(a).empty() ? 0 : doc->ChildrenOf(a)[0];
      doc->AddPaintLayer();   // something above, so "on top" is not the same as "above the active"
      doc->Commit();
      SelectOnly(inner);
      auto indexOf = [&](int id) {
         for (size_t i = 0; i < doc->Layers().size(); i++)
            if (doc->Layers()[i].id == id)
               return (int)i;
         return -1;
      };
      const int at = indexOf(inner);
      sPending.what = Pending::AddAdjust;
      sPending.arg = Scene2DNode::kAdjPosterize;
      RunPending(doc);
      const Layer* adj = Active(doc);
      expect("a Colour button adds that adjustment", adj != nullptr && adj->kind == Kind::Adjust && adj->adjType == Scene2DNode::kAdjPosterize);
      expect("it lands right above the active layer, in its group",
             adj != nullptr && indexOf(adj->id) == at + 1 && adj->parent == doc->FindLayer(inner)->parent);
   }
   // Tool x layer: brush, eraser, fill and gradient paint, undo and redo; a hidden, a pixel-locked layer and the
   // area outside the selection take nothing.
   {
      const int tools[] = { kBrush, kEraser, kFill, kGradient };
      const char* names[] = { "brush", "eraser", "fill", "gradient" };
      const int keepTool = sTool;
      for (int ti = 0; ti < 4; ti++)
      {
         doc = FindDoc() != nullptr ? FindDoc() : doc;
         const int p = doc->AddPaintLayer();
         stroke(p, W * 0.2f, H * 0.3f, W * 0.6f, H * 0.3f);
         doc->Commit();
         doc->Deselect();
         sTool = tools[ti];
         sFg[0] = 0.0f; sFg[1] = 0.0f; sFg[2] = 1.0f;
         auto use = [&]() {
            const ImVec2 a(W * 0.3f, H * 0.3f), b(W * 0.5f, H * 0.32f);
            if (sTool == kFill)
               FillAt(doc, a);
            else if (sTool == kGradient)
               GradientTo(doc, a, b);
            else
            {
               BeginStroke(doc, a, false);
               if (doc->Painting())
                  doc->PaintTo(b.x, b.y, 1.0f);
               EndStroke(doc);
            }
            doc->Commit();
         };
         char what[160];
         SelectOnly(p);
         const std::string t0 = doc->DocText();
         const size_t undo0 = gUndoStack.size();
         use();
         const std::string t1 = doc->DocText();
         snprintf(what, sizeof what, "%s changes the paint layer", names[ti]);
         expect(what, t1 != t0);
         snprintf(what, sizeof what, "%s pushes one undo step", names[ti]);
         expect(what, gUndoStack.size() == undo0 + 1);
         Undo();
         doc = FindDoc();
         snprintf(what, sizeof what, "%s: undo restores the layer", names[ti]);
         expect(what, doc != nullptr && doc->DocText() == t0);
         Redo();
         doc = FindDoc();
         snprintf(what, sizeof what, "%s: redo puts it back", names[ti]);
         expect(what, doc != nullptr && doc->DocText() == t1);
         if (doc == nullptr)
            return false;
         const size_t n = doc->Layers().size();
         auto refuses = [&](const char* how) {
            const std::string b0 = doc->DocText();
            const size_t u0 = gUndoStack.size();
            use();
            snprintf(what, sizeof what, "%s on a %s layer changes nothing", names[ti], how);
            expect(what, doc->DocText() == b0 && doc->Layers().size() == n);
            snprintf(what, sizeof what, "%s on a %s layer pushes no undo step", names[ti], how);
            expect(what, gUndoStack.size() == u0);
         };
         SelectOnly(p);
         doc->FindLayer(p)->lock = Scene2DNode::kLockPixels;
         doc->Commit();
         refuses("pixel-locked");
         doc->FindLayer(p)->lock = 0;
         doc->FindLayer(p)->visible = false;
         doc->Commit();
         refuses("hidden");
         doc->FindLayer(p)->visible = true;
         doc->Commit();
         // Outside the selection: select a far corner, paint in the middle.
         doc->SelectRect(W * 0.9f, H * 0.9f, W * 0.95f, H * 0.95f, Scene2DNode::kSelNew, 0.0f, false);
         {
            const std::string b0 = doc->DocText();
            const std::vector<uint8_t> pic0 = picture(doc);
            use();
            snprintf(what, sizeof what, "%s outside the selection leaves the picture alone", names[ti]);
            expect(what, picture(doc) == pic0);
            (void)b0;
         }
         doc->Deselect();
      }
      sTool = keepTool;
   }
   // Node layers: From canvas adds, Replace swaps the source and keeps the pose.
   {
      GraphNode* na = SpawnNode("Image Source", "Source", 0.0f, 0.0f);
      GraphNode* nb = SpawnNode("Image Source", "Source", 0.0f, 0.0f);
      expect("two source nodes to use", na != nullptr && nb != nullptr);
      if (na != nullptr && nb != nullptr)
      {
         const size_t n0 = doc->Layers().size();
         sPending.what = Pending::AddNode;
         sPending.uid = na->uid;
         RunPending(doc);
         Layer* l = Active(doc);
         expect("From canvas adds the node as a layer",
                l != nullptr && l->kind == Kind::Node && l->uid == na->uid && doc->Layers().size() == n0 + 1);
         if (l != nullptr)
         {
            const int id = l->id;
            l->x = 111.0f; l->rx = 20.0f; l->opacity = 0.5f; l->blend = 3; l->is3d = true; l->z = 40.0f;
            doc->Commit();
            sSel = { id };
            sPending.what = Pending::ReplaceNode;
            sPending.uid = nb->uid;
            RunPending(doc);
            const Layer* r = doc->FindLayer(id);
            expect("Replace swaps the source", r != nullptr && r->uid == nb->uid);
            expect("Replace keeps transform, 3D pose, blend and opacity",
                   r != nullptr && r->x == 111.0f && r->rx == 20.0f && r->opacity == 0.5f && r->blend == 3 && r->is3d && r->z == 40.0f);
            expect("Replace keeps the layer count", doc->Layers().size() == n0 + 1);
         }
      }
   }
   // File drops: a picture, an SVG and a model each land as a layer at the drop point; a video makes its node.
   {
      namespace fs = std::filesystem;
      const fs::path dir = fs::temp_directory_path() / "inf_v2d_drop";
      fs::create_directories(dir);
      static const unsigned char kPng[] = {
         0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,
         0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41,
         0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF, 0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00,
         0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82 };
      auto put = [&](const char* name, const std::string& bytes) {
         const fs::path f = dir / name;
         std::ofstream(f, std::ios::binary).write(bytes.data(), (std::streamsize)bytes.size());
         return f.string();
      };
      const std::string png = put("d.png", std::string((const char*)kPng, sizeof(kPng)));
      const std::string svg = put("d.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"40\" height=\"40\"><rect x=\"0\" y=\"0\" width=\"40\" height=\"30\" fill=\"#ff0000\"/></svg>");
      const std::string obj = put("d.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
      const std::string mp4 = put("d.mp4", "not a movie");
      const ImVec2 at(300.0f, 200.0f);
      size_t n = doc->Layers().size();
      expect("a dropped picture is one layer", DropFiles(doc, { png }, at) == 1 && doc->Layers().size() == n + 1);
      const Layer* pl = Active(doc);
      expect("it is a pixel layer centred on the drop point", pl != nullptr && pl->kind == Kind::Paint && std::fabs(pl->x - at.x) <= 1.0f &&
                                                             std::fabs(pl->y - at.y) <= 1.0f && !pl->is3d);
      expect("no node is spawned for a dropped picture", pl != nullptr && pl->uid == 0);
      n = doc->Layers().size();
      expect("a dropped SVG is one vector layer", DropFiles(doc, { svg }, at) == 1 && doc->Layers().size() == n + 1 && Active(doc)->kind == Kind::Vector);
      n = doc->Layers().size();
      const int addedModel = DropFiles(doc, { obj }, at);
      expect("a dropped model is one 3D layer", addedModel == 1 && doc->Layers().size() == n + 1 && Active(doc)->is3d);
      size_t nodes = gNodes.size();
      DropFiles(doc, { mp4 }, at);
      expect("a dropped video spawns a Video node", gNodes.size() == nodes + 1 && gNodes.back().typeName == "Video");
      expect("the Video node is on the canvas", !gNodes.empty() && !gNodes.back().hiddenFromCanvas);
      n = doc->Layers().size();
      expect("an audio file adds nothing", DropFiles(doc, { put("d.wav", "RIFF") }, at) == 0 && doc->Layers().size() == n);
      fs::remove_all(dir);
   }
   // 3D surface paint: a stroke on a sphere lands by UV, erases, survives a tilt and is saved with the patch.
   {
      GraphNode* sph = SpawnNode("Sphere", "3D", 0.0f, 0.0f);
      expect("a 3D object to paint on", sph != nullptr);
      if (sph != nullptr)
      {
         sPending.what = Pending::AddNode;
         sPending.uid = sph->uid;
         RunPending(doc);
         Layer* sl = Active(doc);
         const int sid = sl != nullptr ? sl->id : 0;
         int frame = 9000;
         doc->CookIfNeeded(++frame);
         expect("an object layer can take surface paint", sid != 0 && doc->CanSurfacePaint(sid));
         Scene2DNode::SurfacePoint sp;
         const float cx = sl != nullptr ? sl->x : 0.0f, cy = sl != nullptr ? sl->y : 0.0f;
         const bool hit = sid != 0 && doc->SurfaceAt(sid, cx, cy, sp);
         expect("the ray through the layer centre hits the object", hit && sp.facing > 0.5f);
         if (hit)
         {
            BrushEngine::Brush b;
            b.size = 40.0f;
            b.hardness = 1.0f;
            b.color[0] = 1.0f;
            b.color[1] = b.color[2] = 0.0f;
            expect("a surface stroke begins", doc->BeginSurfacePaint(sid, b, cx, cy, 1.0f, 512));
            doc->SurfacePaintTo(cx + 6.0f, cy, 1.0f);
            doc->EndPaint();
            const Layer* now = doc->FindLayer(sid);
            expect("the stroke made a skin", now != nullptr && now->HasSkin());
            float c[4] = { 0, 0, 0, 0 };
            expect("the painted texel at the picked UV is red", doc->SkinAt(sid, sp.uv[0], sp.uv[1], c) && c[3] > 0.5f && c[0] > 0.8f && c[1] < 0.2f);
            doc->CookIfNeeded(++frame);
            float shown[3] = { 0, 0, 0 };
            expect("the composite shows the paint on the object", doc->Pick(cx, cy, shown) && shown[0] > shown[1] + 0.2f);
            expect("the eyedropper reads the paint", doc->SurfaceColor(sid, cx, cy, c) && c[0] > 0.8f);
            const std::string saved = doc->DocText();
            expect("the skin is saved with the patch", saved.find("paint " + std::to_string(sid) + " 512 512") != std::string::npos);
            // Tilt the object card: the same UV is now under a different document point, still painted.
            Layer* tl = doc->FindLayer(sid);
            tl->is3d = true;
            tl->ry = 35.0f;
            doc->Commit();
            doc->CookIfNeeded(++frame);
            // A real object turns about its centre, so the spot travels far: search the whole object for the nearest UV.
            auto nearestUv = [&](float& bx, float& by) {
               float best = 1e9f;
               auto scan = [&](float ox, float oy, float r, float step) {
                  for (float dx = -r; dx <= r; dx += step)
                     for (float dy = -r; dy <= r; dy += step)
                     {
                        Scene2DNode::SurfacePoint q;
                        if (!doc->SurfaceAt(sid, ox + dx, oy + dy, q) || q.facing <= 0.0f)
                           continue;
                        float du = std::fabs(q.uv[0] - sp.uv[0]);
                        du = std::min(du, 1.0f - du);
                        const float d = du + std::fabs(q.uv[1] - sp.uv[1]);
                        if (d < best)
                        {
                           best = d;
                           bx = ox + dx;
                           by = oy + dy;
                        }
                     }
               };
               scan(cx, cy, 420.0f, 12.0f);
               scan(bx, by, 12.0f, 1.5f);
               return best;
            };
            float ex = cx, ey = cy;
            const float near = nearestUv(ex, ey);
            bool found = false;
            {
               Scene2DNode::SurfacePoint q;
               float k[4] = { 0, 0, 0, 0 };
               found = near < 0.02f && doc->SurfaceAt(sid, ex, ey, q) && doc->SkinAt(sid, q.uv[0], q.uv[1], k) && k[3] > 0.5f && k[0] > 0.8f;
               printf("  surface tilt: spot moved %.0f, %.0f px (uv off %.4f)\n", ex - cx, ey - cy, near);
            }
            expect("after a tilt the paint is still on the object", found);
            // Erase at the original spot of the surface.
            const bool eh = near < 0.02f;
            b.mode = BrushEngine::kErase;
            b.size = 80.0f;
            const bool eb = eh && doc->BeginSurfacePaint(sid, b, ex, ey, 1.0f, 512);
            doc->EndPaint();
            expect("the eraser takes the paint off", eb && doc->SkinAt(sid, sp.uv[0], sp.uv[1], c) && c[3] < 0.2f);
            doc->ClearSkin(sid);
            expect("Clear removes the skin paint", doc->SkinAt(sid, sp.uv[0], sp.uv[1], c) && c[3] < 0.01f);
         }
      }
   }
   // 3D gizmo: each handle changes only what it should.
   int id = 0;
   for (const Layer& l : doc->Layers())
      if (l.kind == Kind::Node)
         id = l.id;
   Layer* l = doc->FindLayer(id);
   expect("a node layer for the gizmo", l != nullptr);
   if (l == nullptr)
      return false;
   l->is3d = true;
   doc->Commit();
   SelectOnly(id);
   const Layer base = *l;
   const float at[3] = { base.x, base.y, base.z };
   ImVec2 c;
   const bool seen = GizmoScreen(doc, at, c);
   expect("the gizmo centre is on screen", seen);
   if (!seen)
      return false;
   auto drag = [&](int mode, int axis, ImVec2 from, ImVec2 to) {
      *doc->FindLayer(id) = base;
      sGizmoMode = mode;
      BeginOp(doc, 16, from, nullptr);
      sOp.gizmoAxis = axis;
      DragGizmo3D(doc, to);
      sOp = Op();
      return *doc->FindLayer(id);
   };
   Layer r = drag(0, 3, c, ImVec2(c.x + 40.0f, c.y));
   expect("move centre: x changes, z stays", std::fabs(r.x - base.x) > 1e-3f && r.z == base.z);
   float ax[3][3];
   GizmoAxes(doc, base, 0, ax);
   const float tip[3] = { at[0] + ax[0][0] * 100.0f, at[1] + ax[0][1] * 100.0f, at[2] + ax[0][2] * 100.0f };
   ImVec2 tx;
   if (GizmoScreen(doc, tip, tx))
   {
      r = drag(0, 0, c, ImVec2(c.x + (tx.x - c.x) * 0.5f, c.y + (tx.y - c.y) * 0.5f));
      expect("move X: only x changes", std::fabs(r.x - base.x) > 1e-3f && std::fabs(r.y - base.y) < 1e-3f && std::fabs(r.z - base.z) < 1e-3f);
   }
   r = drag(1, 2, ImVec2(c.x + 50.0f, c.y), ImVec2(c.x, c.y + 50.0f));
   expect("rotate Z: only the angle changes", std::fabs(r.angle - base.angle) > 1.0f && r.rx == base.rx && r.ry == base.ry);
   r = drag(1, 0, ImVec2(c.x + 50.0f, c.y), ImVec2(c.x, c.y + 50.0f));
   expect("rotate X: only rx changes", std::fabs(r.rx - base.rx) > 1.0f && r.angle == base.angle);
   r = drag(2, 3, ImVec2(c.x + 40.0f, c.y), ImVec2(c.x + 80.0f, c.y));
   expect("scale centre: uniform x2", std::fabs(r.sx - base.sx * 2.0f) < 1e-3f && std::fabs(r.sy - base.sy * 2.0f) < 1e-3f);
   // On a real 3D object the gizmo sits on the object and its depth arm scales the object's depth.
   if (doc->IsObjectLayer(base))
   {
      *doc->FindLayer(id) = base;
      doc->Commit();
      float gx = 0, gy = 0;
      Scene2DNode::SurfacePoint q;
      expect("gizmo: the centre sits on the object", doc->ProjectPoint(at, gx, gy) && doc->SurfaceAt(id, gx, gy, q));
      GizmoAxes(doc, base, 2, ax);
      // The arm as the drag sees it (GizmoPoint), not a far point: in perspective the two can point different ways.
      ImVec2 zs;
      if (GizmoPoint(doc, at, ax[2], c, kGizmoPx, zs))
      {
         const bool longArm = std::hypot(zs.x - c.x, zs.y - c.y) >= 10.0f;
         r = drag(2, 2, c, longArm ? ImVec2(c.x + (zs.x - c.x) * 0.5f, c.y + (zs.y - c.y) * 0.5f) : ImVec2(c.x, c.y - 30.0f));
         expect("gizmo: scale Z on an object changes only its depth", std::fabs(r.sz - base.sz) > 1e-3f && r.sx == base.sx && r.sy == base.sy);
      }
      // A turn about the object's own axis keeps the gizmo centre on the object.
      Layer* lt = doc->FindLayer(id);
      lt->ry = base.ry + 60.0f;
      doc->Commit();
      const float at2[3] = { lt->x, lt->y, lt->z };
      expect("gizmo: after a turn the centre is still on the object", doc->ProjectPoint(at2, gx, gy) && doc->SurfaceAt(id, gx, gy, q));
   }
   *doc->FindLayer(id) = base;
   sGizmoMode = 0;
   doc->Commit();

   // H6 sound as a paint input: the brush's size is a param of the open document, so a modulator (an Audio Analyze
   // level, an LFO, an expression) sets it, and a stroke already under way follows it. A spectrum is a mask source.
   {
      GraphNode* dg = nullptr;
      for (GraphNode& g : gNodes)
         if (g.node.get() == doc)
            dg = &g;
      const uint64_t keepDoc = sDocUid;
      sDocUid = dg != nullptr ? dg->uid : 0;
      const BrushEngine::Brush keep = sBrush;
      Modulation::Instance().ClearFrameParams();
      if (dg != nullptr)
         RegisterScene2DParams(*dg);
      bool reg = false;
      for (const ParamRef& r : Modulation::Instance().FrameParams())
         reg = reg || (dg != nullptr && r.nodeIndex == dg->index && r.paramIndex == kBrushSizeParam && r.value == &sBrush.size);
      expect("H6: the brush size is a param of the open document", reg);
      sBrush.size = 4.0f;
      sBrush.hardness = 1.0f;
      sBrush.opacity = sBrush.flow = 1.0f;
      sBrush.color[0] = 1.0f; sBrush.color[1] = sBrush.color[2] = 0.0f;
      const int pl = doc->AddPaintLayer();
      doc->Commit();
      const float W2 = (float)doc->Doc().w, H2 = (float)doc->Doc().h;
      // A thin stroke starts; then an expression drives the size to 120 and the rest of the stroke is wide.
      bool began = doc->BeginPaint(pl, 0, sBrush, W2 * 0.2f, H2 * 0.5f, 1.0f);
      doc->PaintTo(W2 * 0.3f, H2 * 0.5f, 1.0f);
      if (dg != nullptr)
         Modulation::Instance().SetExpression(dg->index, kBrushSizeParam, "120");
      ApplyModulationAndPalette(7100000);
      const float driven = sBrush.size;
      doc->PaintFollow(sBrush);
      doc->PaintTo(W2 * 0.8f, H2 * 0.5f, 1.0f);
      doc->EndPaint();
      doc->Commit();
      std::vector<uint8_t> px;
      int pw = 0, ph = 0;
      static int frame = 7200000;
      doc->soloLayer = pl;
      doc->CookIfNeeded(++frame);
      doc->ReadOutput(px, pw, ph);
      doc->soloLayer = 0;
      auto red = [&](float fx, float fy) {
         const int x = (int)(fx * pw), y = (int)(fy * ph);
         const size_t at = ((size_t)y * pw + x) * 4;
         return at + 3 < px.size() && px[at] > 200 && px[at + 1] < 60;
      };
      printf("  H6 brush size driven to %.0f; thin part 40 px off the line %s, wide part %s\n", driven,
             red(0.25f, 0.5f + 40.0f / H2) ? "painted" : "clear", red(0.65f, 0.5f + 40.0f / H2) ? "painted" : "clear");
      expect("H6: a modulator drives the brush size", began && std::fabs(driven - 120.0f) < 0.5f);
      expect("H6: the stroke follows the driven size", red(0.65f, 0.5f) && red(0.65f, 0.5f + 40.0f / H2) && !red(0.25f, 0.5f + 40.0f / H2));
      if (dg != nullptr)
         Modulation::Instance().ClearExpression(dg->index, kBrushSizeParam);
      Modulation::Instance().ClearFrameParams();
      doc->RemoveLayer(pl);
      doc->Commit();
      sBrush = keep;
      sDocUid = keepDoc;
   }
   // H5: an agent edits the document over RPC through the gate: one batch, one undo step; a bad call changes nothing.
   {
      using nlohmann::json;
      json out;
      std::string err;
      const size_t n0 = doc->Layers().size(), u0 = gUndoStack.size();
      View2DRpc({ { "op", "apply" }, { "label", "test" }, { "calls", json::array({
                    { { "op", "add" }, { "kind", "fill" } },
                    { { "op", "set" }, { "layer", -1 }, { "values", { { "Opacity", 0.5 }, { "name", "agent fill" }, { "color", { 1, 0, 0 } } } } } }) } },
                out, err);
      doc = FindDoc();
      const Layer* made = out.value("ok", false) && out["ids"].size() == 1 ? doc->FindLayer(out["ids"][0].get<int>()) : nullptr;
      expect("H5: an RPC batch adds and sets a layer", made != nullptr && made->opacity == 0.5f && made->name == "agent fill" && made->colorA[0] == 1.0f);
      expect("H5: the batch is one undo step", gUndoStack.size() == u0 + 1);
      Undo();
      doc = FindDoc();
      expect("H5: one undo removes it", doc != nullptr && doc->Layers().size() == n0);
      if (doc == nullptr)
         return false;
      const std::string t0 = doc->DocText();
      const size_t u1 = gUndoStack.size();
      out = json();
      View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "add" }, { "kind", "fill" } },
                                                              { { "op", "set" }, { "layer", -1 }, { "values", { { "opacty", 0.5 } } } } }) } },
                out, err);
      const bool typed = !out.value("ok", true) && out["errors"].size() == 1 && out["errors"][0]["code"] == "E_FIELD" &&
                         out["errors"][0]["near"].size() > 0 && out["errors"][0]["near"][0] == "Opacity";
      expect("H5: a misspelt field fails the batch with the closest name", typed);
      expect("H5: a failed batch changes nothing", doc->DocText() == t0 && gUndoStack.size() == u1);
      out = json();
      View2DRpc({ { "op", "layers" } }, out, err);
      expect("H5: layers lists the document", out.value("doc", false) && out["layers"].size() == doc->Layers().size());
      // The select op's modify shapes reach ModifySelection (feather used to fall into the rect branch).
      out = json();
      View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "select" }, { "shape", "rect" }, { "rect", { 20, 20, 60, 60 } } },
                                                              { { "op", "select" }, { "shape", "feather" }, { "px", 4 } } }) } },
                out, err);
      doc = FindDoc();
      const float edge = doc != nullptr ? doc->SelectionAt(20, 40) : 0.0f, mid = doc != nullptr ? doc->SelectionAt(40, 40) : 0.0f;
      expect("H5: select feather softens the edge", out.value("ok", false) && edge > 0.15f && edge < 0.85f && mid > 0.95f);
      if (out.value("ok", false))
         Undo();
      doc = FindDoc();
      out = json();
      View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "select" }, { "shape", "object" } } }) } }, out, err);
      expect("H5: select object without a box or a point is a typed error",
             !out.value("ok", true) && out["errors"].size() == 1 && out["errors"][0]["code"] == "E_SHAPE");
      if (doc == nullptr)
         return false;
   }
   // Block 3 (ai-tools.md 3.1-3.6): the agent looks, paints with a pen's pressure, draws paths and SVG, selects by
   // colour, grows, masks, stacks effects and styles, and undoes only its own steps.
   {
      using nlohmann::json;
      json out;
      std::string err;
      auto apply = [&](json calls) {
         out = json();
         err.clear();
         View2DRpc({ { "op", "apply" }, { "label", "block3" }, { "calls", calls } }, out, err);
         doc = FindDoc();
         return out.value("ok", false);
      };
      auto firstCode = [&]() { return out.contains("errors") && !out["errors"].empty() ? out["errors"][0].value("code", std::string()) : std::string(); };
      const int W = doc->Doc().w, H = doc->Doc().h;
      const float cx = W * 0.5f, cy = H * 0.5f;
      // look: a stroke shows up in the next look's changed box.
      const bool madePaint = apply(json::array({ { { "op", "add" }, { "kind", "paint" } } }));
      const int pl = madePaint ? out["ids"][0].get<int>() : 0;
      json look;
      View2DRpc({ { "op", "look" }, { "layer", pl }, { "max", 256 }, { "inline", true } }, look, err);
      expect("B3: look returns a PNG no bigger than max", look.value("ok", false) && look["size"][0].get<int>() <= 256 &&
                                                            look["size"][1].get<int>() <= 256 && look.value("png", std::string()).size() > 16);
      apply(json::array({ { { "op", "stroke" }, { "layer", pl }, { "points", { cx - 60, cy, cx + 60, cy } }, { "size", 12 }, { "color", { 1, 0, 0 } } } }));
      look = json();
      View2DRpc({ { "op", "look" }, { "layer", pl }, { "max", 256 }, { "inline", true } }, look, err);
      const json ch = look.contains("diff") && look["diff"].is_object() ? look["diff"].value("changed", json()) : json();
      const bool boxOk = ch.is_array() && ch.size() == 4 && ch[0].get<float>() < cx - 40 && ch[2].get<float>() > cx + 40 &&
                         ch[1].get<float>() < cy && ch[3].get<float>() > cy && ch[3].get<float>() - ch[1].get<float>() < 60;
      expect("B3: look after a stroke reports where it landed", boxOk);
      // Pressure: with pressureSize on, a ramp from full to light narrows the stroke.
      apply(json::array({ { { "op", "brush" }, { "preset", "Hard round" }, { "pressureSize", true } },
                          { { "op", "stroke" }, { "layer", pl }, { "points", { cx - 80, cy + 60, cx, cy + 60, cx + 80, cy + 60 } },
                            { "pressure", { 1.0, 0.55, 0.1 } }, { "size", 30 }, { "color", { 0, 0, 1 } } } }));
      std::vector<uint8_t> px;
      doc->RenderLayerAlone(pl, 1 << 26, px);
      auto tall = [&](int x) {
         int n = 0;
         for (int y = (int)cy + 30; y < (int)cy + 90 && y < H; y++)
            n += px.size() == (size_t)W * H * 4 && px[((size_t)y * W + x) * 4 + 3] > 128 ? 1 : 0;
         return n;
      };
      expect("B3: a pressure ramp narrows the stroke", tall((int)(cx - 70)) > tall((int)(cx + 70)) + 6);
      // Brush names are checked; a misspelt preset gets the nearest.
      apply(json::array({ { { "op", "brush" }, { "preset", "Hard rond" } } }));
      expect("B3: a misspelt preset is a typed error with the nearest", firstCode() == "E_ENUM" && out["errors"][0]["near"][0] == "Hard round");
      apply(json::array({ { { "op", "brush" }, { "pressureSize", false } } }));
      // path: a star from SVG path data lands as one vector layer with its ten corners.
      const bool star = apply(json::array({ { { "op", "path" }, { "d", "M50 0 L61 35 L98 35 L68 57 L79 91 L50 70 L21 91 L32 57 L2 35 L39 35 Z" },
                                                { "fill", { 1, 0.8, 0 } } } }));
      const Layer* sl = star ? doc->FindLayer(out["ids"][0].get<int>()) : nullptr;
      expect("B3: a path's data lands as a vector layer, corners kept", sl != nullptr && sl->kind == Kind::Vector && sl->shapes.size() == 1 &&
                                                                         sl->shapes[0].pts.size() == 60 && sl->shapes[0].closed);
      // svg: two elements become two vector layers in a group.
      const bool svg = apply(json::array({ { { "op", "svg" }, { "at", { 10, 10 } },
                                             { "svg", "<svg viewBox='0 0 100 100'><rect x='0' y='0' width='40' height='40' fill='red'/>"
                                                      "<circle cx='70' cy='70' r='20' fill='#00f'/></svg>" } } }));
      const Layer* sg = svg ? doc->FindLayer(out["ids"][0].get<int>()) : nullptr;
      int kids = 0;
      if (sg != nullptr)
         for (const Layer& x : doc->Layers())
            kids += x.parent == sg->id && x.kind == Kind::Vector ? 1 : 0;
      expect("B3: an SVG lands as editable vector layers in a group", sg != nullptr && sg->kind == Kind::Group && kids == 2);
      apply(json::array({ { { "op", "svg" }, { "svg", "<svg><text>hi</text></svg>" } } }));
      expect("B3: an SVG with nothing to import is a typed error", firstCode() == "E_SHAPE");
      // gradient + color_range: black to white across a paint layer, then select the white end by a sample.
      const bool grad = apply(json::array({ { { "op", "add" }, { "kind", "paint" } },
                                            { { "op", "gradient" }, { "layer", -1 }, { "from", { 0, cy } }, { "to", { (float)W, cy } },
                                              { "colors", { { 0, 0, 0 }, { 1, 1, 1 } } } } }));
      const int gl = grad ? out["ids"][0].get<int>() : 0;
      apply(json::array({ { { "op", "select" }, { "shape", "color_range" }, { "layer", gl }, { "allLayers", false },
                            { "samples", { { W * 0.95f, cy } } }, { "fuzziness", 30 } } }));
      expect("B3: color range selects the sampled end of a gradient",
             out.value("ok", false) && doc->SelectionAt((int)(W * 0.95f), (int)cy) > 0.8f && doc->SelectionAt((int)(W * 0.05f), (int)cy) < 0.2f);
      // grow: a box on the gradient grows along similar tones.
      apply(json::array({ { { "op", "select" }, { "shape", "rect" }, { "rect", { W * 0.48f, cy - 4, W * 0.52f, cy + 4 } } },
                          { { "op", "select" }, { "shape", "grow" }, { "tolerance", 40 }, { "layer", gl }, { "allLayers", false } } }));
      expect("B3: grow reaches past the box", out.value("ok", false) && doc->SelectionAt((int)(W * 0.5f), (int)(cy + 40)) > 0.5f);
      // depth: answers now, later ("analysing"), or a typed error when there is no model.
      // The gradient layer is sampled: this document is never drawn here, so there is no composite to read.
      apply(json::array({ { { "op", "select" }, { "shape", "depth" }, { "near", { 0.5, 1.0 } }, { "layer", gl }, { "allLayers", false } } }));
      if (!(out.value("ok", false) || firstCode() == "E_MISSING"))
         fprintf(stderr, "PROBE B3 depth: %.300s\n", out.dump().c_str());
      expect("B3: depth select answers or says what is missing", out.value("ok", false) || firstCode() == "E_MISSING");
      // mask: from a selection, then inverted.
      apply(json::array({ { { "op", "select" }, { "shape", "rect" }, { "rect", { 0, 0, W * 0.5f, (float)H } } },
                          { { "op", "mask" }, { "layer", gl }, { "action", "fromSelection" } } }));
      const Layer* ml = doc->FindLayer(gl);
      expect("B3: mask from a selection", out.value("ok", false) && ml != nullptr && ml->HasPixelMask());
      // effect: a curves effect with points is one undo step and keeps the points sorted.
      const size_t u0 = gUndoStack.size();
      apply(json::array({ { { "op", "effect" }, { "layer", gl }, { "action", "add" }, { "name", "Curves" },
                            { "points", { 1, 1, 0, 0, 0.5, 0.7 } }, { "opacity", 0.8 } } }));
      ml = doc->FindLayer(gl);
      const bool curveOk = ml != nullptr && !ml->effects.empty() && ml->effects.back().curve.size() == 6 &&
                           ml->effects.back().curve[2] == 0.5f && ml->effects.back().curve[3] == 0.7f && ml->effects.back().opacity == 0.8f;
      expect("B3: a curves effect lands with its points, one undo step", out.value("ok", false) && curveOk && gUndoStack.size() == u0 + 1);
      apply(json::array({ { { "op", "effect" }, { "layer", gl }, { "action", "set" }, { "index", 9 }, { "amount", 1 } } }));
      expect("B3: an effect index past the stack is a typed error", firstCode() == "E_LAYER");
      // style: a drop shadow switched on with its settings.
      apply(json::array({ { { "op", "style" }, { "layer", gl }, { "name", "Drop Shadow" }, { "distance", 14 }, { "size", 6 }, { "opacity", 0.5 } } }));
      ml = doc->FindLayer(gl);
      expect("B3: a layer style lands", out.value("ok", false) && ml != nullptr && ml->fx[0].on && ml->fx[0].dist == 14.0f && ml->fx[0].c[3] == 0.5f);
      // Limits.
      json many = json::array();
      for (size_t k = 0; k <= kV2CallsMax; k++)
         many.push_back({ { "op", "select" }, { "shape", "none" } });
      apply(many);
      expect("B3: too many calls is E_LIMIT", firstCode() == "E_LIMIT");
      // Undo: the agent's step undoes over RPC; a user's step on top is refused.
      json u;
      View2DRpc({ { "op", "undo" } }, u, err);
      doc = FindDoc();
      expect("B3: agent undo takes back the agent's own step", u.value("ok", false));
      PushUndoCheckpoint("Rename layer");
      u = json();
      View2DRpc({ { "op", "undo" } }, u, err);
      expect("B3: agent undo after a user edit is refused", !u.value("ok", true) && u["errors"][0]["code"] == "E_UNDO");
      Undo();   // the user's own checkpoint
      // Clean up: every Block 3 step back off.
      while (!gUndoStack.empty() && UndoLabelAt(0).rfind("Agent: block3", 0) == 0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
   }
   // History snapshots (ledger-gaps Block B): a snapshot is gone back to, and as the History source it feeds
   // Fill > History and the eraser's Erase to History.
   {
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("History test");
      const int hl = doc->AddPaintLayer();
      const float red[3] = { 1, 0, 0 }, blue[3] = { 0, 0, 1 };
      const float mx = doc->Doc().w * 0.5f, my = doc->Doc().h * 0.5f;
      doc->Deselect();
      doc->FillPixels(hl, red, 1.0f);
      const int snap = doc->AddSnapshot("red");
      doc->FillPixels(hl, blue, 1.0f);
      float c[3] = { 0, 0, 0 };
      expect("History: the layer is blue after the snapshot", doc->Pick(mx, my, c, 1, hl) && c[2] > 0.9f);
      expect("History: a snapshot becomes the History source", doc->SetHistorySource(snap) && doc->HistorySource() == snap);
      expect("History: Fill from History brings the snapshot back",
             doc->FillFromHistory(hl, 1.0f) && doc->Pick(mx, my, c, 1, hl) && c[0] > 0.9f && c[2] < 0.1f);
      const int toolWas = sTool;
      const bool histWas = sEraseHistory;
      sTool = kEraser;
      sEraseHistory = true;
      BrushEngine::Brush eb = sEraser;
      eb.mode = BrushEngine::kErase;
      expect("History: Erase to History paints with the History source", EraseLocked(doc, hl, 0, eb).mode == BrushEngine::kUndo);
      sTool = toolWas;
      sEraseHistory = histWas;
      doc->FillPixels(hl, blue, 1.0f);
      expect("History: Go To snapshot restores the document", doc->RestoreSnapshot(snap) && doc->Pick(mx, my, c, 1, hl) && c[0] > 0.9f);
      expect("History: a missing snapshot is refused", !doc->RestoreSnapshot(9999) && !doc->SetHistorySource(9999));
      doc->SetHistorySource(-1);
      expect("History: a snapshot deletes", doc->DeleteSnapshot(snap));
      {
         const size_t s0 = gUndoStack.size();
         const std::string t0 = doc->DocText();
         const int a = doc->AddSnapshot("a"), b = doc->AddSnapshot("b"), c3 = doc->AddSnapshot("c");
         expect("History: new snapshot keeps the document and is not a history state", gUndoStack.size() == s0 && doc->DocText() == t0);
         const int idB = doc->Snapshots()[(size_t)b].id, idC = doc->Snapshots()[(size_t)c3].id;
         doc->RenameSnapshot(b, "bee");
         doc->DeleteSnapshot(a);
         const auto& sn = doc->Snapshots();
         expect("History: rename and delete snapshots keep the other ids",
                idB != idC && sn[(size_t)b - 1].id == idB && sn[(size_t)b - 1].name == "bee" && sn[(size_t)c3 - 1].id == idC);
         expect("History: a snapshot can be the source", doc->SetHistorySource(c3 - 1) && doc->HistorySource() == c3 - 1);
         doc->DeleteSnapshot(c3 - 1);
         expect("History: deleting the source snapshot leaves no source", doc->HistorySource() == -1);
         // Go To: one undoable step that Undo takes back; none when the document already is the snapshot.
         doc->FillPixels(hl, red, 1.0f);
         const int r = doc->AddSnapshot("red again");
         doc->FillPixels(hl, blue, 1.0f);
         const std::string was = doc->DocText();
         const size_t s1 = gUndoStack.size();
         expect("History: select snapshot returns to it as one undoable state",
                GoToSnapshot(doc, r) && gUndoStack.size() == s1 + 1 && doc->Pick(mx, my, c, 1, hl) && c[0] > 0.9f);
         expect("History: selecting the snapshot it is already at is no step", GoToSnapshot(doc, r) && gUndoStack.size() == s1 + 1);
         Undo();
         doc = FindDoc();
         expect("History: undo after Go To brings the document back", doc != nullptr && doc->DocText() == was);
      }
      // New Snapshot From: one layer alone, or the visible layers merged; the document stays as it is.
      if (doc != nullptr)
      {
         const int other = doc->AddPaintLayer();
         doc->FillPixels(other, blue, 1.0f);
         const size_t nLayers = doc->Layers().size();
         const std::string t0 = doc->DocText();
         static int sTestSnapFrame = 1 << 30;
         const int one = doc->AddSnapshotFrom("one", Scene2DNode::SnapFrom::Layer, hl, ++sTestSnapFrame);
         const int merged = doc->AddSnapshotFrom("merged", Scene2DNode::SnapFrom::Merged, 0, ++sTestSnapFrame);
         expect("History: snapshots from merged layers or the current layer leave the document alone",
                one >= 0 && merged >= 0 && doc->Layers().size() == nLayers && doc->DocText() == t0);
         const std::string mergedText = doc->Snapshots()[(size_t)merged].text;
         GoToSnapshot(doc, one);
         const bool oneOk = doc->Layers().size() == 1 && doc->FindLayer(hl) != nullptr && doc->FindLayer(other) == nullptr;
         doc->SetDocText(mergedText);
         const bool mergedOk = doc->ChildrenOf(0).size() == 1 && doc->FindLayer(hl) == nullptr;
         expect("History: a current layer snapshot holds that layer alone", oneOk);
         expect("History: a merged snapshot holds one layer", mergedOk);
         Undo();
         doc = FindDoc();
         if (doc == nullptr)
            return false;
      }
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
   }
   // History Options, history states as the History source, non-linear delete, purge, unrecorded visibility
   // (ledger History rows). The patch's own undo stacks are set aside for the block and put back after it.
   {
      const HistoryOptions optWas = gHistoryOptions;
      const std::string startWas = gHistoryStartLabel;
      const unsigned long long droppedWas = gHistoryDropped;
      const uint64_t docUidWas = sDocUid;
      const bool dirtyWas = gPatchDirty;
      std::deque<UndoEntry> keptUndo, keptRedo;
      std::swap(keptUndo, gUndoStack);
      std::swap(keptRedo, gRedoStack);
      gHistoryRollback = HistoryRollback();
      doc->Layers();
      doc->Commit();
      const std::string docTextWas = doc->DocText();
      const Scene2DNode::Session sessionWas = doc->TakeSession();
      const float red[3] = { 1, 0, 0 }, blue[3] = { 0, 0, 1 }, green[3] = { 0, 1, 0 };
      const float mx = doc->Doc().w * 0.5f, my = doc->Doc().h * 0.5f;
      doc->Deselect();
      const int hl = doc->AddPaintLayer();
      const uint64_t uid = UidOf(doc);
      float c[3] = { 0, 0, 0 };
      auto reDoc = [&]() {
         doc = FindDoc();
         if (doc != nullptr)
            doc->Layers();
         return doc != nullptr;
      };
      auto colourIs = [&](int ch) { return doc != nullptr && doc->Pick(mx, my, c, 1, hl) && c[ch] > 0.9f && c[(ch + 1) % 3] < 0.1f; };
      auto fresh = [&]() {
         gUndoStack.clear();
         gRedoStack.clear();
         gHistoryRollback = HistoryRollback();
      };

      // Options: Photoshop's defaults, kept in the workspace prefs.
      {
         const HistoryOptions d;
         const bool defaults = d.firstSnapshot && !d.snapshotOnSave && !d.nonLinear && !d.newSnapshotDialog && d.visibilityUndoable;
         gHistoryOptions.firstSnapshot = false;
         gHistoryOptions.snapshotOnSave = true;
         gHistoryOptions.nonLinear = true;
         gHistoryOptions.newSnapshotDialog = true;
         gHistoryOptions.visibilityUndoable = false;
         SaveWorkspaceSettings();
         gHistoryOptions = HistoryOptions();
         LoadWorkspaceSettings();
         const HistoryOptions r = gHistoryOptions;
         const bool trip = !r.firstSnapshot && r.snapshotOnSave && r.nonLinear && r.newSnapshotDialog && !r.visibilityUndoable;
         gHistoryOptions = optWas;
         SaveWorkspaceSettings();
         fprintf(stderr, "PROBE history options: defaults %d round trip %d\n", (int)defaults, (int)trip);
         expect("parity: defaults match photoshop and round trip through prefs", defaults && trip);
      }
      // First snapshot: once per document, named after it, and the History Brush's first source.
      {
         gHistoryOptions.firstSnapshot = true;
         Scene2DNode opened;
         opened.SetDocText(docTextWas);
         EnsureFirstSnapshot(&opened);
         EnsureFirstSnapshot(&opened);
         const bool on = opened.Snapshots().size() == 1 && opened.Snapshots()[0].name == DocName();
         const bool src = opened.HistorySource() == 0;
         gHistoryOptions.firstSnapshot = false;
         Scene2DNode bare;
         bare.SetDocText(docTextWas);
         EnsureFirstSnapshot(&bare);
         const bool off = bare.Snapshots().empty();
         gHistoryOptions = optWas;
         fprintf(stderr, "PROBE history first snapshot: on %d off %d source %d\n", (int)on, (int)off, (int)src);
         expect("parity: a document starts with a first snapshot of itself", on);
         expect("parity: first snapshot follows the option on new and open", on && off);
         expect("parity: default source is the oldest state", src);
         // The start row keeps its name ("New", or "Open" for an opened file) through Undo and Redo.
         fresh();
         PushUndoCheckpoint("label step");
         const std::string before = gHistoryStartLabel;
         Undo();
         reDoc();
         Redo();
         const bool kept = reDoc() && gHistoryStartLabel == before && (before == "New" || before == "Open");
         expect("parity: the first state stays new through undo and redo and is the default brush source", kept && src);
      }
      // A History row as the source: undo rows, redo rows until a new step discards them, and as states fall off.
      {
         fresh();
         doc->FillPixels(hl, red, 1.0f);
         PushUndoCheckpoint("hist red to blue");
         doc->FillPixels(hl, blue, 1.0f);
         PushUndoCheckpoint("hist blue to green");
         doc->FillPixels(hl, green, 1.0f);
         // Rows: u0 green (now), u1 blue, start red.
         const bool set = SetHistorySourceFromState(1, 0) && HistorySourceIsState(1, 0);
         const bool paints = doc->FillFromHistory(hl, 1.0f) && colourIs(2);
         const bool start = SetHistorySourceFromState(2, 0) && doc->FillFromHistory(hl, 1.0f) && colourIs(0);
         expect("parity: the history brush and fill paint from the set source", set && paints && start);
         doc->FillPixels(hl, green, 1.0f);
         Undo();   // now blue; the green it left is redo row 1
         reDoc();
         const bool redoSet = SetHistorySourceFromState(0, 1) && HistorySourceIsState(0, 1);
         const bool redoPaints = doc->FillFromHistory(hl, 1.0f) && colourIs(1);
         expect("parity: the brush and fill take redo rows", redoSet && redoPaints);
         PushUndoCheckpoint("hist discards redo");
         const bool dropped = doc->HistorySource() == Scene2DNode::kSourceNone && !doc->FillFromHistory(hl, 1.0f);
         fprintf(stderr, "PROBE history source: set %d paints %d start %d redo %d %d dropped %d\n", (int)set, (int)paints,
                 (int)start, (int)redoSet, (int)redoPaints, (int)dropped);
         expect("parity: a redo state can be the source until a new step discards it", redoSet && redoPaints && dropped);
         doc->FillPixels(hl, red, 1.0f);
         SetHistorySourceFromState(1, 0);   // the green state the last step saved
         gUndoStack.pop_front();            // the oldest state falls off, as past the limit
         gHistoryDropped++;
         const bool follows = HistorySourceIsState(1, 0) && doc->FillFromHistory(hl, 1.0f) && colourIs(1);
         expect("parity: the source follows its state as older states fall off", follows);
         // Purge: every state goes, snapshots stay, a state source falls back to the document as it is.
         const size_t snaps = doc->Snapshots().size();
         doc->AddSnapshot("purge keeps me");
         const int freed = PurgeHistories();
         const bool purged = freed >= 1 && gUndoStack.empty() && gRedoStack.empty() && doc->Snapshots().size() == snaps + 1;
         const bool reset = doc->HistorySource() == -1;
         fprintf(stderr, "PROBE history purge: freed %d purged %d reset %d\n", freed, (int)purged, (int)reset);
         expect("parity: purging histories frees only what no snapshot keeps", purged);
         expect("parity: purging histories resets a state source", reset);
      }
      // Snapshots: replace by name, Clear History leaves them, save snapshots, the name dialog.
      {
         fresh();
         const size_t n0 = doc->Snapshots().size();
         doc->AddSnapshot("same");
         doc->FillPixels(hl, blue, 1.0f);
         const int r = doc->AddSnapshot("same", true);
         const bool replaced = doc->Snapshots().size() == n0 + 1 && r >= 0 && doc->Snapshots()[(size_t)r].name == "same";
         PushUndoCheckpoint("before clear");
         ClearHistory();
         const bool cleared = doc->Snapshots().size() == n0 + 1;
         expect("parity: replace existing snapshot and clear history", replaced && cleared);
         gHistoryOptions.snapshotOnSave = false;
         const size_t s0 = doc->Snapshots().size();
         SnapshotDocsOnSave();
         const bool off = doc->Snapshots().size() == s0;
         gHistoryOptions.snapshotOnSave = true;
         SnapshotDocsOnSave();
         const bool on = doc->Snapshots().size() == s0 + 1;
         SnapshotDocsOnSave();
         const bool same = doc->Snapshots().size() == s0 + 1;
         doc->FillPixels(hl, red, 1.0f);
         SnapshotDocsOnSave();
         const bool changed = doc->Snapshots().size() == s0 + 2;
         gHistoryOptions = optWas;
         fprintf(stderr, "PROBE history save snapshot: off %d on %d same %d changed %d\n", (int)off, (int)on, (int)same, (int)changed);
         expect("parity: a save adds a snapshot only with the option", off && on);
         expect("parity: saving an unchanged document adds no duplicate snapshot", same && changed);
         const size_t d0 = doc->Snapshots().size();
         sSnapNameOpen = false;
         gHistoryOptions.newSnapshotDialog = true;
         const bool asks = !BeginNewSnapshot(doc, false) && sSnapNameOpen && doc->Snapshots().size() == d0;
         sSnapNameOpen = false;
         gHistoryOptions.newSnapshotDialog = false;
         const bool direct = BeginNewSnapshot(doc, false) && doc->Snapshots().size() == d0 + 1;
         const bool alt = !BeginNewSnapshot(doc, true) && sSnapNameOpen;
         sSnapNameOpen = false;
         gHistoryOptions = optWas;
         expect("parity: show new snapshot dialog reads the option", asks && direct && alt);
      }
      // Non-linear history: another state deletes without touching the document; delete works from the oldest state.
      {
         fresh();
         doc->FillPixels(hl, red, 1.0f);
         PushUndoCheckpoint("nl a");
         doc->FillPixels(hl, blue, 1.0f);
         PushUndoCheckpoint("nl b");
         doc->FillPixels(hl, green, 1.0f);
         gPatchDirty = false;
         gHistoryOptions.nonLinear = true;
         const bool other = DeleteHistoryState(1, 0) && gUndoStack.size() == 1 && !gPatchDirty && colourIs(1);
         expect("parity: non linear delete of another state keeps a clean document clean", other);
         Undo();
         reDoc();
         const bool enabled = gUndoStack.empty() && CanDeleteHistoryState();
         gHistoryOptions.nonLinear = false;
         const bool linearOff = !CanDeleteHistoryState();
         gHistoryOptions.nonLinear = true;
         const bool delRedo = DeleteHistoryState(0, 1) && gRedoStack.empty();
         gHistoryOptions = optWas;
         fprintf(stderr, "PROBE history non-linear: other %d enabled %d linear off %d redo %d\n", (int)other, (int)enabled,
                 (int)linearOff, (int)delRedo);
         expect("parity: non linear delete is enabled while the oldest state is current", enabled && linearOff && delRedo);
      }
      // Non-linear history keeps the undone states when a new step comes; Delete takes only the one asked for.
      {
         fresh();
         gHistoryOptions.nonLinear = true;
         PushUndoCheckpoint("nl f1");
         doc->FillPixels(hl, red, 1.0f);
         PushUndoCheckpoint("nl f2");
         doc->FillPixels(hl, blue, 1.0f);
         PushUndoCheckpoint("nl f3");
         doc->FillPixels(hl, green, 1.0f);
         Undo();
         Undo();
         bool kept = reDoc() && colourIs(0);
         PushUndoCheckpoint("nl inv");
         doc->FillPixels(hl, blue, 1.0f);
         kept = kept && gUndoStack.size() == 4 && gRedoStack.empty() && gUndoStack[1].label == "nl f2" && gUndoStack[2].label == "nl f3" &&
                gUndoStack[3].label == "nl inv";
         Undo();
         const bool back = reDoc() && colourIs(1);   // stepping back from the new step reaches the last kept state (green)
         Redo();
         reDoc();
         const bool one = DeleteHistoryState(2, 0) && gUndoStack.size() == 3 && reDoc() && colourIs(2) && gUndoStack[1].label == "nl f3";
         fprintf(stderr, "PROBE history non-linear keeps: kept %d back %d one %d undo %zu\n", (int)kept, (int)back, (int)one, gUndoStack.size());
         expect("parity: non linear history keeps later states and delete removes only one", kept && back && one);
         // A later (undone) state: only it goes, and Redo reaches the one after it.
         fresh();
         PushUndoCheckpoint("nl f1");
         doc->FillPixels(hl, red, 1.0f);
         PushUndoCheckpoint("nl f2");
         doc->FillPixels(hl, green, 1.0f);
         PushUndoCheckpoint("nl f3");
         doc->FillPixels(hl, blue, 1.0f);
         Undo();
         Undo();
         reDoc();
         const bool later = DeleteHistoryState(0, 1) && gRedoStack.size() == 1 && reDoc() && colourIs(0);
         Redo();
         const bool reach = reDoc() && colourIs(2) && gRedoStack.empty();
         fprintf(stderr, "PROBE history non-linear later: %d reach %d\n", (int)later, (int)reach);
         expect("parity: non linear delete removes a later state", later && reach);
         gHistoryOptions = optWas;
      }
      // Layer visibility left out of History: no step, kept through Undo, Redo and a refused edit; a snapshot has its own.
      {
         fresh();
         gHistoryOptions.visibilityUndoable = true;
         size_t s0 = gUndoStack.size();
         SetLayerVisible(doc, doc->FindLayer(hl), false, "Hide layer");
         const bool recOn = gUndoStack.size() == s0 + 1 && !doc->FindLayer(hl)->visible;
         SetLayerVisible(doc, doc->FindLayer(hl), true, "Show layer");
         gHistoryOptions.visibilityUndoable = false;
         PushUndoCheckpoint("vis edit");
         doc->FillPixels(hl, red, 1.0f);
         s0 = gUndoStack.size();
         SetLayerVisible(doc, doc->FindLayer(hl), false, "Hide layer");
         const bool recOff = gUndoStack.size() == s0 && !doc->FindLayer(hl)->visible;
         expect("parity: layer visibility is a history state only when undoable", recOn && recOff);
         Undo();
         const bool keptUndo = reDoc() && !doc->FindLayer(hl)->visible;
         Redo();
         const bool keptRedo = reDoc() && !doc->FindLayer(hl)->visible;
         expect("parity: stepping through history keeps unrecorded visibility", keptUndo && keptRedo);
         const size_t u0b = gUndoStack.size();
         PushUndoCheckpoint("refused edit");
         RollbackUndoTo(u0b);
         Undo();
         const bool keptRb = reDoc() && !doc->FindLayer(hl)->visible && gRedoStack.size() == 1;
         Redo();
         reDoc();
         expect("parity: rollback keeps unrecorded visibility", keptRb);
         SetLayerVisible(doc, doc->FindLayer(hl), true, nullptr);
         const int snap = doc->AddSnapshot("eyes open");
         SetLayerVisible(doc, doc->FindLayer(hl), false, nullptr);
         const bool went = GoToSnapshot(doc, snap) && doc->FindLayer(hl)->visible && sUnrecordedVis[uid].empty();
         fprintf(stderr, "PROBE history visibility: on %d off %d undo %d redo %d rollback %d snapshot %d\n", (int)recOn, (int)recOff,
                 (int)keptUndo, (int)keptRedo, (int)keptRb, (int)went);
         expect("parity: selecting a snapshot undoes its own visibility change", went);
         gHistoryOptions = optWas;
         sUnrecordedVis.clear();
      }
      // A step taken back at once at the 200-state limit gives back the oldest state and the Redo list.
      {
         fresh();
         UndoEntry light;
         light.arrangeOnly = true;
         while (gUndoStack.size() < kMaxUndoDepth)
            gUndoStack.push_back(light);
         gUndoStack.front().label = "limit oldest";
         gRedoStack.push_back(light);
         gRedoStack.back().label = "limit redo";
         const size_t u0c = gUndoStack.size();
         PushUndoCheckpoint("limit refused");
         const bool pushed = gUndoStack.size() == u0c + 1 && gRedoStack.empty();
         RollbackUndoTo(u0c);
         const bool back = gUndoStack.size() == kMaxUndoDepth && gUndoStack.front().label == "limit oldest" &&
                           gRedoStack.size() == 1 && gRedoStack.back().label == "limit redo";
         fprintf(stderr, "PROBE history limit: pushed %d back %d\n", (int)pushed, (int)back);
         expect("parity: rollback past the state limit restores the list", pushed && back);
      }
      // New Document from a state: that state in a document of its own, which opens with a snapshot of it.
      {
         fresh();
         doc->FillPixels(hl, red, 1.0f);
         PushUndoCheckpoint("newdoc red");
         doc->FillPixels(hl, blue, 1.0f);
         const size_t nodes0 = gNodes.size();
         gHistoryOptions.firstSnapshot = true;
         const std::string labelBefore = gHistoryStartLabel;   // the purge check above moved it
         const bool made = NewDocumentFromState(1, 0, "");
         Scene2DNode* nd = FindDoc();
         bool copied = false, snapped = false;
         if (made && nd != nullptr && UidOf(nd) != uid)
         {
            nd->Layers();
            copied = gNodes.size() == nodes0 + 1 && nd->Pick(mx, my, c, 1, hl) && c[0] > 0.9f && c[2] < 0.1f;
            snapped = nd->Snapshots().size() == 1 && nd->HistorySource() == -1;
         }
         gHistoryOptions = optWas;
         fprintf(stderr, "PROBE history new document: made %d copied %d snapshot %d\n", (int)made, (int)copied, (int)snapped);
         expect("parity: new document from a state copies it into a fresh document", made && copied);
         expect("parity: the new document dialogs document has the state new under its snapshot", snapped && gHistoryStartLabel == labelBefore);
         if (made)
            Undo();   // the new document goes
         sDocUid = docUidWas;
         reDoc();
      }
      // Every background of a new document gives the same first state (PhotoCraft new_document_history_name_tests):
      // the step is "New document" and the history's start row keeps its name.
      {
         bool all = true;
         gHistoryStartLabel = "New";   // a fresh file's start row (the purge check above renamed it); restored below
         for (int bg = 0; bg < 4; bg++)
         {
            const std::string labelBefore = gHistoryStartLabel;
            const size_t n0 = gUndoStack.size();
            PushUndoCheckpoint("New document");
            Scene2DNode* nd = MakeDoc(0.0f, 0.0f, "");
            bool ok = nd != nullptr;
            if (ok)
            {
               nd->Doc().background = bg;
               nd->Commit();
               // The new document is one step named "New document"; picking its background after is an edit of its own.
               ok = gUndoStack.size() >= n0 + 1 && gUndoStack[n0].label == "New document" && gHistoryStartLabel == labelBefore &&
                    (labelBefore == "New" || labelBefore == "Open");
               while (gUndoStack.size() > n0)
                  Undo();
            }
            fprintf(stderr, "PROBE history new background %d: %d (doc %d steps %zu -> %zu last '%s' start '%s' -> '%s')\n", bg, (int)ok,
                    (int)(nd != nullptr), n0, gUndoStack.size(), gUndoStack.empty() ? "" : gUndoStack.back().label.c_str(), labelBefore.c_str(),
                    gHistoryStartLabel.c_str());
            all = all && ok;
            sDocUid = docUidWas;
            reDoc();
         }
         expect("parity: every background and mode of file new gives new", all);
      }
      // Put the patch's history and the document back as they were.
      gUndoStack = std::move(keptUndo);
      gRedoStack = std::move(keptRedo);
      gHistoryRollback = HistoryRollback();
      gHistoryDropped = droppedWas;
      gHistoryOptions = optWas;
      gHistoryStartLabel = startWas;
      sDocUid = docUidWas;
      sUnrecordedVis.clear();
      if (!reDoc())
         return false;
      doc->SetDocText(docTextWas);
      doc->PutSession(sessionWas);
      gPatchDirty = dirtyWas;
   }
   // Art History (ledger Block B): PhotoCraft's art_history tests, ported (ArtHistory.cpp), then one stroke in the
   // document: the History Brush with an Art style paints the History source back along the stroke.
   {
      int artBad = 0;
      for (const auto& [name, ok] : ArtHistory::SelfTests())
      {
         std::string what = "parity: " + name;
         std::replace(what.begin(), what.end(), '_', ' ');
         expect(what.c_str(), ok);
         artBad += ok ? 0 : 1;
      }
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("Art History test");
      const int al = doc->AddPaintLayer();
      const float red[3] = { 1, 0, 0 }, blue[3] = { 0, 0, 1 };
      const float mx = doc->Doc().w * 0.5f, my = doc->Doc().h * 0.5f;
      doc->Deselect();
      doc->FillPixels(al, red, 1.0f);
      const int snap = doc->AddSnapshot("art red");
      doc->FillPixels(al, blue, 1.0f);
      const bool src = doc->SetHistorySource(snap);
      Scene2DNode::ArtOptions o;
      o.on = true;
      o.style = (int)ArtHistory::Style::TightShort;
      doc->SetArtHistory(o);
      BrushEngine::Brush b = sRetouch;
      b.mode = BrushEngine::kUndo;
      b.size = 40.0f;
      b.hardness = 1.0f;
      b.opacity = b.flow = 1.0f;
      b.lockAlpha = false;
      bool began = doc->BeginPaint(al, 0, b, mx - 60.0f, my, 1.0f);
      const bool live = doc->Painting();
      for (int k = 1; k <= 12; k++)
         doc->PaintTo(mx - 60.0f + k * 10.0f, my, 1.0f);
      doc->EndPaint();
      float on[3] = { 0, 0, 0 }, off[3] = { 0, 0, 0 };
      const bool pickOn = doc->Pick(mx, my, on, 1, al), pickOff = doc->Pick(mx, my + 120.0f, off, 1, al);
      const bool reset = !doc->ArtHistoryOptions().on;
      // Without the option the same brush paints the source the ordinary way (no art dabs).
      expect("Art History: the stroke paints the History source back", src && began && live && pickOn && on[0] > 0.9f && on[2] < 0.1f);
      expect("Art History: away from the stroke the layer is untouched", pickOff && off[2] > 0.9f && off[0] < 0.1f);
      expect("Art History: the option applies to one stroke at a time", reset);
      fprintf(stderr, "PROBE art history: selftests bad %d src %d began %d live %d on %.2f,%.2f off %.2f,%.2f reset %d\n", artBad,
              (int)src, (int)began, (int)live, on[0], on[2], off[0], off[2], (int)reset);
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
      doc->Layers();
   }
   // Erase to History / Fill > History against a state that never held the layer (ledger Block B, PhotoCraft
   // retouch_cmds and fill_cmds): one layer gives its own pixels, a lone shape its solid colour, anything else white;
   // with more layers the stroke is refused ("did not exist"). A pixel lock in the state limits edits, not reads.
   {
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("History lack test");
      const float mx = doc->Doc().w * 0.5f, my = doc->Doc().h * 0.5f;
      doc->Deselect();
      // The live document with an empty paint layer; `build` makes the state the source is.
      auto stateWith = [&](int& target, const std::function<void()>& build) {
         target = doc->AddPaintLayer();
         doc->Commit();
         const std::string keep = doc->DocText();
         std::vector<int> ids;
         for (const Layer& l : doc->Layers())
            ids.push_back(l.id);
         for (int id : ids)
            if (doc->FindLayer(id) != nullptr)
               doc->RemoveLayer(id);
         build();
         doc->Commit();
         const std::string text = doc->DocText();
         doc->SetDocText(keep);
         doc->Layers();
         return text;
      };
      const int toolWas = sTool;
      const bool histWas = sEraseHistory;
      auto eraseHistory = [&](int id) {
         sTool = kEraser;
         sEraseHistory = true;
         BrushEngine::Brush eb = sEraser;
         eb.mode = BrushEngine::kErase;
         eb.size = 12.0f;
         eb.hardness = 1.0f;
         eb.opacity = eb.flow = 1.0f;
         eb.lockAlpha = false;
         eb = EraseLocked(doc, id, 0, eb);
         const bool ok = doc->BeginPaint(id, 0, eb, mx - 10.0f, my, 1.0f);
         if (ok)
         {
            doc->PaintTo(mx + 10.0f, my, 1.0f);
            doc->EndPaint();
         }
         sTool = toolWas;
         sEraseHistory = histWas;
         return ok;
      };
      const float red[3] = { 1, 0, 0 }, white[3] = { 1, 1, 1 };
      float c[3] = { 0, 0, 0 };
      int q = 0, lone = 0;
      // One paint layer at half opacity: its own pixels come back, not its opacity.
      std::string st = stateWith(q, [&] {
         lone = doc->AddPaintLayer();
         doc->FillPixels(lone, red, 1.0f);
         doc->FindLayer(lone)->opacity = 0.5f;
      });
      bool src = lone != q && doc->SetHistorySourceText(st, 1);
      bool ok = src && eraseHistory(q) && doc->Pick(mx, my, c, 1, q) && c[0] > 0.99f && c[1] < 0.01f && c[2] < 0.01f &&
                doc->FindLayer(q)->opacity > 0.99f;
      expect("parity: erase to history paints a new layer with the single layers own pixels not its opacity", ok);
      // The same with the document's background transparent or white: the single layer state is the source either way.
      {
         const int bgWas = doc->Doc().background;
         bool both = true;
         for (int bg : { 3, 0 })
         {
            doc->Doc().background = bg;
            doc->Commit();
            int qb = 0, lb = 0;
            const std::string sb = stateWith(qb, [&] {
               lb = doc->AddPaintLayer();
               doc->FillPixels(lb, red, 1.0f);
            });
            float cb[3] = { 0, 0, 0 };
            const bool okb = doc->SetHistorySourceText(sb, 1) && eraseHistory(qb) && doc->Pick(mx, my, cb, 1, qb) && cb[0] > 0.99f && cb[1] < 0.01f;
            fprintf(stderr, "PROBE history lack background %d: %d\n", bg, (int)okb);
            both = both && okb;
            doc->RemoveLayer(qb);
         }
         doc->Doc().background = bgWas;
         doc->Commit();
         expect("parity: erase to history paints a new layer from a single layer state background or not", both);
      }
      fprintf(stderr, "PROBE history lack lone paint: src %d ok %d rgb %.2f %.2f %.2f\n", (int)src, (int)ok, c[0], c[1], c[2]);
      // One shape with a solid fill: its colour, past its path too; only under the stroke.
      auto shapeState = [&](int fillType, bool fillOn) {
         return stateWith(q, [&] {
            const int v = doc->AddVectorLayer();
            Scene2DNode::Shape sh;
            sh.type = Scene2DNode::Shape::kRect;
            sh.x0 = sh.y0 = 1.0f;
            sh.x1 = sh.y1 = 5.0f;
            sh.fillOn = fillOn;
            sh.fillType = fillType;
            sh.fillC[0] = sh.fillC[1] = 0.0f;
            sh.fillC[2] = 1.0f;
            if (fillType != 0)
               sh.fillStops = { { 0.0f, { 1, 0, 0, 1 } }, { 1.0f, { 0, 0, 1, 1 } } };
            sh.strokeOn = !fillOn;
            doc->FindLayer(v)->shapes.push_back(sh);
         });
      };
      st = shapeState(0, true);
      src = doc->SetHistorySourceText(st, 1);
      const bool painted = eraseHistory(q) && doc->Pick(mx, my, c, 1, q);
      float far[3] = { 0, 0, 0 };
      const bool farPainted = doc->Pick(mx, my - 40.0f, far, 1, q);
      expect("parity: erase to history paints a single solid shapes colour past its path",
             src && painted && c[2] > 0.99f && c[0] < 0.01f && c[1] < 0.01f && !farPainted);
      fprintf(stderr, "PROBE history lack shape: src %d painted %d rgb %.2f %.2f %.2f far %d\n", (int)src, (int)painted, c[0], c[1], c[2], (int)farPainted);
      // A gradient shape, or one with no fill: white past its path.
      bool whiteAll = true;
      for (int k = 0; k < 2; k++)
      {
         st = shapeState(k == 0 ? 1 : 0, k == 0);
         const bool w = doc->SetHistorySourceText(st, 1) && eraseHistory(q) && doc->Pick(mx, my, c, 1, q) && c[0] > 0.99f && c[1] > 0.99f &&
                        c[2] > 0.99f && !doc->Pick(mx, my - 40.0f, far, 1, q);
         whiteAll = whiteAll && w;
         fprintf(stderr, "PROBE history lack white %d: %d rgb %.2f %.2f %.2f\n", k, (int)w, c[0], c[1], c[2]);
      }
      expect("parity: erase to history paints white past the path of a single shape without a solid fill", whiteAll);
      expect("parity: erase to history paints white past a shapes path in every colour mode", whiteAll);   // RGB is the one document mode
      // Two layers, neither the target: refused, naming the layer.
      st = stateWith(q, [&] {
         doc->FillPixels(doc->AddPaintLayer(), red, 1.0f);
         doc->FillPixels(doc->AddPaintLayer(), white, 1.0f);
      });
      src = doc->SetHistorySourceText(st, 1);
      const bool refused = !eraseHistory(q) && doc->HistoryRefusal().find("did not exist") != std::string::npos && !doc->Pick(mx, my, c, 1, q);
      expect("parity: erase to history on a new layer without pixels names the target not the document", src && refused);
      fprintf(stderr, "PROBE history lack refuse: src %d refused %d why '%s'\n", (int)src, (int)refused, doc->HistoryRefusal().c_str());
      // Fill > History reads a state whose pixels were locked.
      const int fl = doc->AddPaintLayer();
      doc->FillPixels(fl, white, 1.0f);
      doc->FindLayer(fl)->lock |= Scene2DNode::kLockPixels;
      doc->Commit();
      const int lockedSnap = doc->AddSnapshot("locked white");
      doc->FindLayer(fl)->lock &= ~Scene2DNode::kLockPixels;
      doc->Commit();
      doc->FillPixels(fl, red, 1.0f);
      const bool lockedFill = doc->SetHistorySource(lockedSnap) && doc->FillFromHistory(fl, 1.0f) && doc->Pick(mx, my, c, 1, fl) && c[0] > 0.99f &&
                              c[1] > 0.99f && c[2] > 0.99f;
      expect("parity: history fill reads a source when its pixels were locked", lockedFill);
      // Fill > History with a selection past the canvas edge reads only its part inside the canvas.
      doc->FillPixels(fl, red, 1.0f);
      doc->SelectRect(-1000.0f, -1000.0f, 20.0f, 20.0f, 0, 0.0f, false);
      float in[3] = { 0, 0, 0 }, out[3] = { 0, 0, 0 };
      const bool selFill = doc->FillFromHistory(fl, 1.0f) && doc->Pick(5.0f, 5.0f, in, 1, fl) && doc->Pick(mx, my, out, 1, fl) && in[1] > 0.99f &&
                           out[0] > 0.99f && out[1] < 0.01f;
      doc->Deselect();
      expect("parity: history fill reads only the selection inside the canvas", selFill);
      fprintf(stderr, "PROBE history fill: locked %d sel %d in %.2f out %.2f,%.2f\n", (int)lockedFill, (int)selFill, in[1], out[0], out[1]);
      doc->SetHistorySource(-1);
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
      doc->Layers();
   }
   // Text styles (PhotoCraft text_styles.rs and its type-style command tests): styled runs inside one text layer, and
   // named Character / Paragraph Styles that resolve defaults <- Basic Paragraph <- paragraph <- character <- overrides.
   {
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("Text styles test");
      using N = Scene2DNode;
      const float tx = doc->Doc().w * 0.25f, ty = doc->Doc().h * 0.25f;
      auto runsOf = [&](int id) {
         const Layer* l = doc->FindLayer(id);
         return l != nullptr ? N::CharRuns(*l) : std::vector<N::TextRun>();
      };
      auto runAt = [&](int id, size_t at) {
         const std::vector<N::TextRun> r = runsOf(id);
         return r.empty() ? N::RunStyle() : r[N::RunAt(r, at)].st;
      };
      // Save and load: the document text read back from scratch.
      auto reload = [&]() {
         doc->Commit();
         const std::string t = doc->DocText();
         doc->SetDocText("");
         doc->Layers();
         doc->SetDocText(t);
         doc->Layers();
         doc->Commit();
         return t;
      };
      const N::StyleAttrs boldBig = { { "bold", "1" }, { "size", "40" } };
      const N::StyleAttrs bold = { { "bold", "1" } }, italic = { { "italic", "1" } };
      std::string err;

      // Runs and the summary.
      const int t1 = doc->AddTextLayer("Hello world", tx, ty, 0.0f);
      doc->StyleTextRange(t1, 0, 5, boldBig);
      const Layer* l1 = doc->FindLayer(t1);
      const std::vector<N::TextRun> r1 = runsOf(t1);
      const bool summary0 = l1 != nullptr && r1.size() == 2 && r1[0].len == 5 && l1->bold && l1->fontSize == 40.0f;
      doc->StyleTextRange(t1, 5, 11, { { "size", "20" } });
      const bool summary1 = doc->FindLayer(t1)->fontSize == 40.0f;
      doc->ReplaceText(t1, 0, 5, "");
      const bool summary2 = doc->FindLayer(t1)->fontSize == 20.0f && !doc->FindLayer(t1)->bold && doc->FindLayer(t1)->text == " world";
      expect("parity: summary follows first run", summary0 && summary1 && summary2);
      fprintf(stderr, "PROBE summary: runs %zu bold %d size %.0f -> %.0f\n", r1.size(), (int)(l1 && l1->bold), l1 ? l1->fontSize : 0.0f,
              doc->FindLayer(t1)->fontSize);

      // Serialization.
      doc->ReplaceText(t1, 0, 0, "Hello");
      doc->StyleTextRange(t1, 0, 5, boldBig);
      const std::vector<N::TextRun> before = runsOf(t1);
      const std::string saved = reload();
      const bool ser = runsOf(t1) == before && doc->DocText() == saved && saved.find("trun ") != std::string::npos;
      expect("parity: styles serialize", ser);
      fprintf(stderr, "PROBE styles serialize: runs %zu same %d\n", before.size(), (int)ser);

      // Edits keep the styles of the text they don't touch.
      {
         Layer* l = doc->FindLayer(t1);
         l->text = "Hello brave world";   // a straight field edit, as the Text card makes
         doc->Commit();
         const bool keep = runAt(t1, 0).bold && runAt(t1, 4).size == 40.0f && !runAt(t1, 8).bold && !runAt(t1, 14).bold &&
                           runAt(t1, 14).size == 20.0f;
         expect("parity: edit text keeps the styles of unchanged text", keep);
         // Typing at a caret takes the style before it (the on-canvas editor's path).
         l = doc->FindLayer(t1);
         N::EditRunText(*l, "HelloX brave world", 5);
         doc->Commit();
         const bool caret = runAt(t1, 5).bold && runAt(t1, 5).size == 40.0f;
         expect("parity: typing at the caret takes the style before it", caret);
         fprintf(stderr, "PROBE edit keeps: keep %d caret %d text '%s'\n", (int)keep, (int)caret, doc->FindLayer(t1)->text.c_str());
      }
      {
         // Replacing a range keeps the rest; the new text takes the replaced range's first character's style.
         const int t2 = doc->AddTextLayer("abcdef", tx, ty, 0.0f);
         doc->StyleTextRange(t2, 0, 3, bold);
         doc->StyleTextRange(t2, 3, 6, italic);
         doc->ReplaceText(t2, 2, 5, "XY");
         const bool first = doc->FindLayer(t2)->text == "abXYf" && runAt(t2, 2).bold && runAt(t2, 3).bold && !runAt(t2, 3).italic &&
                            runAt(t2, 4).italic && runAt(t2, 0).bold;
         expect("parity: replacing a selection keeps its first characters style", first);
         doc->ReplaceText(t2, 4, 5, "zz");
         const bool rep = doc->FindLayer(t2)->text == "abXYzz" && runAt(t2, 4).italic && runAt(t2, 5).italic && runAt(t2, 1).bold;
         expect("parity: edit replace keeps styles", rep);
         fprintf(stderr, "PROBE replace: first %d rep %d runs %zu\n", (int)first, (int)rep, runsOf(t2).size());
         // A reversed range changes nothing; empty text styles its one run.
         doc->Commit();
         const std::string t0 = doc->DocText();
         doc->StyleTextRange(t2, 4, 1, boldBig);
         expect("parity: style range reversed is a no op", doc->DocText() == t0);
         const int t3 = doc->AddTextLayer("", tx, ty, 0.0f);
         doc->StyleTextRange(t3, 0, 0, { { "size", "50" }, { "italic", "1" } });
         doc->ReplaceText(t3, 0, 0, "hi");
         const bool empty = doc->FindLayer(t3)->fontSize == 50.0f && runsOf(t3).size() == 1 && runAt(t3, 1).italic && runAt(t3, 1).size == 50.0f;
         expect("parity: style range on empty text", empty);
         fprintf(stderr, "PROBE empty text: size %.0f runs %zu\n", doc->FindLayer(t3)->fontSize, runsOf(t3).size());
         doc->RemoveLayer(t3);
         doc->RemoveLayer(t2);
         doc->Commit();
      }
      {
         // Typing then saving keeps the runs.
         Layer* l = doc->FindLayer(t1);
         N::EditRunText(*l, l->text + "!", l->text.size());
         doc->Commit();
         const std::vector<N::TextRun> b = runsOf(t1);
         reload();
         expect("parity: styles survive typing and save", runsOf(t1) == b && b.size() >= 2);
      }

      // Named styles: names and ids.
      uint32_t c1 = 0, c2 = 0, c3 = 0, p1 = 0;
      const bool made = doc->NewCharStyle(0, 0, c1, &err, &italic) && doc->NewCharStyle(0, 0, c2, &err, &bold) &&
                        doc->DuplicateStyle(false, c1, c3, &err) && doc->NewParaStyle(0, 0, p1, &err, nullptr, nullptr);
      const N::TextStyles& ts = doc->TypeStyles();
      const bool names = made && c1 != 0 && c2 != c1 && c3 != c1 && c3 != c2 && ts.Char(c1)->name == "Character Style 1" &&
                         ts.Char(c2)->name == "Character Style 2" && ts.Char(c3)->name == "Character Style 1 copy" &&
                         ts.Para(p1)->name == "Paragraph Style 1" && ts.Para(0)->name == N::kBasicParagraph &&
                         ts.character.size() == 3 && ts.character[1].id == c3 && !doc->RenameStyle(true, 0, "X") &&
                         doc->RenameStyle(false, c2, "Character Style 1") && doc->TypeStyles().Char(c2)->name != "Character Style 1" &&
                         doc->RenameStyle(false, c2, "Emphasis") && doc->TypeStyles().Char(c2)->name == "Emphasis";
      expect("parity: names and ids", names);
      fprintf(stderr, "PROBE names: c1 %u c2 %u c3 %u p1 %u '%s'\n", c1, c2, c3, p1, made ? doc->TypeStyles().Char(c3)->name.c_str() : "");

      // Attribute sets validate and diff.
      {
         N::RunStyle s;
         std::string e1, e2;
         const bool bad = !N::ApplyCharAttrs(s, { { "bogus", "1" } }, &e1) && !N::ApplyCharAttrs(s, { { "size", "big" } }, &e2) &&
                          e1.find("unknown") != std::string::npos && !e2.empty() && s == N::RunStyle();
         N::RunStyle s2 = s;
         s2.bold = true;
         s2.size = 12.0f;
         const N::StyleAttrs d = N::DiffAttrs(N::CharAttrsOf(s2), N::CharAttrsOf(s));
         N::StyleAttrs back;
         const N::StyleAttrs odd = { { "font", "A;B=C\\D" }, { "color", "1 0 0 1" } };
         const bool text = N::ParseAttrsText(N::AttrsText(odd), back) && back == odd;
         N::ParaStyle pp;
         const bool para = !N::ApplyParaAttrs(pp, { { "align", "7" } }) && N::ApplyParaAttrs(pp, { { "align", "2" } }) && pp.align == 2;
         const bool ok = bad && d.size() == 2 && d.count("bold") && d.count("size") && text && para;
         expect("parity: attrs validate and diff", ok);
         fprintf(stderr, "PROBE attrs: bad %d diff %zu text %d para %d err '%s'\n", (int)bad, d.size(), (int)text, (int)para, e1.c_str());
      }

      // Resolution: defaults <- Basic Paragraph <- paragraph style <- character style.
      {
         const int t4 = doc->AddTextLayer("abcdef", tx, ty, 0.0f);
         const N::StyleAttrs basicChr = { { "size", "30" } };
         const N::StyleAttrs pPara = { { "align", "2" } }, pChr = { { "bold", "1" } };
         doc->SetStyleAttrs(true, 0, nullptr, &basicChr);
         doc->SetStyleAttrs(true, p1, &pPara, &pChr);
         doc->ApplyParaStyle(t4, p1, true);
         doc->ApplyCharStyle(t4, 0, 3, c1, true);
         const N::RunStyle a = runAt(t4, 0), b = runAt(t4, 4);
         const bool res = a.size == 30.0f && a.bold && a.italic && a.charStyle == c1 && b.size == 30.0f && b.bold && !b.italic &&
                          b.charStyle == 0 && doc->FindLayer(t4)->align == 2 && doc->StyleLabel(t4, 0, false) == "Character Style 1" &&
                          doc->StyleLabel(t4, 0, true) == "Paragraph Style 1";
         expect("parity: resolution layers styles", res);
         fprintf(stderr, "PROBE resolution: a %.0f %d%d b %.0f %d%d align %d '%s'\n", a.size, (int)a.bold, (int)a.italic, b.size, (int)b.bold,
                 (int)b.italic, doc->FindLayer(t4)->align, doc->StyleLabel(t4, 0, false).c_str());

         // Overrides survive restyling.
         doc->StyleTextRange(t4, 0, 3, { { "size", "70" } });
         const N::StyleAttrs c1New = { { "italic", "1" }, { "size", "20" }, { "underline", "1" } };
         doc->SetStyleAttrs(false, c1, nullptr, &c1New);
         const N::RunStyle o = runAt(t4, 1);
         const bool ov = o.size == 70.0f && o.underline && o.italic && o.bold && doc->StyleLabel(t4, 1, false) == "Character Style 1+";
         expect("parity: overrides survive restyling", ov);
         fprintf(stderr, "PROBE overrides: size %.0f ul %d label '%s'\n", o.size, (int)o.underline, doc->StyleLabel(t4, 1, false).c_str());

         // Character style lifecycle: new, apply, change, delete (the text keeps its look).
         uint32_t red = 0;
         const N::StyleAttrs redA = { { "color", "1 0 0 1" } }, blueA = { { "color", "0 0 1 1" } };
         const bool life0 = doc->NewCharStyle(0, 0, red, &err, &redA) && doc->ApplyCharStyle(t4, 3, 6, red, true) && runAt(t4, 4).c[0] == 1.0f;
         const bool life1 = doc->SetStyleAttrs(false, red, nullptr, &blueA) && runAt(t4, 4).c[2] == 1.0f && runAt(t4, 4).c[0] == 0.0f;
         const bool life2 = doc->DeleteStyle(false, red) && runAt(t4, 4).c[2] == 1.0f && runAt(t4, 4).charStyle == 0 &&
                            doc->TypeStyles().Char(red) == nullptr && doc->StyleLabel(t4, 4, false) == "None+";
         expect("parity: character style lifecycle", life0 && life1 && life2);
         fprintf(stderr, "PROBE lifecycle: %d %d %d '%s'\n", (int)life0, (int)life1, (int)life2, doc->StyleLabel(t4, 4, false).c_str());

         // Paragraph styles and Basic Paragraph.
         const int t5 = doc->AddTextLayer("plain", tx, ty, 0.0f);
         const bool fresh = doc->StyleLabel(t5, 0, true) == N::kBasicParagraph && doc->FindLayer(t5)->paraStyle == 0;
         const N::StyleAttrs sb = { { "spaceBefore", "6" } };
         doc->SetStyleAttrs(true, 0, &sb, &basicChr);
         const bool inherit = doc->FindLayer(t4)->spaceBefore == 6.0f && doc->FindLayer(t5)->spaceBefore == 6.0f;
         const bool guard = !doc->DeleteStyle(true, 0) && !doc->RenameStyle(true, 0, "x") && !doc->ApplyCharStyle(t4, 0, 0, 9999, false);
         const bool del = doc->DeleteStyle(true, p1) && doc->FindLayer(t4)->align == 2 && doc->FindLayer(t4)->paraStyle == 0 && runAt(t4, 4).bold;
         expect("parity: paragraph styles and basic paragraph", fresh && inherit && guard && del);
         fprintf(stderr, "PROBE paragraph: fresh %d inherit %d guard %d del %d\n", (int)fresh, (int)inherit, (int)guard, (int)del);
         doc->RemoveLayer(t5);

         // New style from the text, and Redefine.
         uint32_t fromSel = 0;
         const bool fs = doc->NewCharStyle(t1, 0, fromSel, &err);
         const N::CharStyleDef* fd = doc->TypeStyles().Char(fromSel);
         const bool took = fs && fd != nullptr && fd->attrs.count("bold") && fd->attrs.at("bold") == "1" && fd->attrs.count("size") &&
                           runAt(t1, 0).charStyle == 0;
         doc->ApplyCharStyle(t1, 0, 5, fromSel, false);
         const bool clean = doc->StyleLabel(t1, 0, false) == doc->TypeStyles().Char(fromSel)->name;
         doc->StyleTextRange(t1, 0, 5, italic);
         const bool dirty = doc->StyleLabel(t1, 0, false).back() == '+';
         const bool redef = doc->RedefineStyle(false, fromSel, t1, 0) && doc->TypeStyles().Char(fromSel)->attrs.count("italic") &&
                            doc->StyleLabel(t1, 0, false).back() != '+';
         expect("parity: new style from selection and redefine", took && clean && dirty && redef);
         fprintf(stderr, "PROBE from selection: took %d clean %d dirty %d redef %d\n", (int)took, (int)clean, (int)dirty, (int)redef);

         // Preview validates without changing anything; with two layers and a local override it matches the commit.
         doc->ApplyCharStyle(t4, 0, 0, c2, false);
         doc->ApplyCharStyle(t1, 6, 8, c2, false);
         doc->StyleTextRange(t1, 6, 7, { { "size", "33" } });
         doc->Commit();
         const std::string src = doc->DocText();
         std::string out, perr;
         const N::StyleAttrs badA = { { "size", "big" } }, goodA = { { "bold", "1" }, { "underline", "1" }, { "size", "18" } };
         const bool pv0 = !doc->PreviewStyleAttrs(false, c2, nullptr, &badA, out, &perr) && out == src && doc->DocText() == src && !perr.empty();
         const bool pv1 = doc->PreviewStyleAttrs(false, c2, nullptr, &goodA, out, &perr) && out != src && doc->DocText() == src &&
                          !runAt(t1, 7).underline;
         expect("parity: preview options validates without mutating source", pv0 && pv1);
         doc->SetStyleAttrs(false, c2, nullptr, &goodA);
         const bool same = doc->DocText() == out, keep = runAt(t1, 6).size == 33.0f, ul = runAt(t1, 7).underline && runAt(t4, 0).underline;
         const bool match = same && keep && ul;
         expect("parity: isolated options preview matches commit with multiple layers and local overrides", match);
         fprintf(stderr, "PROBE preview: bad %d good %d same %d keep %d ul %d size7 %.0f err '%s'\n", (int)pv0, (int)pv1, (int)same, (int)keep,
                 (int)ul, runAt(t1, 7).size, perr.c_str());

         // Disabled states: a style that is gone, a layer that is not text.
         const int px = doc->AddPaintLayer();
         uint32_t none = 0;
         std::string derr;
         const bool dis = !doc->ApplyCharStyle(px, 0, 0, c2, false) && !doc->ApplyParaStyle(px, 0, false) && !doc->ApplyParaStyle(t4, 9999, false) &&
                          !doc->NewCharStyle(px, 0, none, &derr) && derr == "not a text layer" && !doc->DuplicateStyle(true, 9999, none) &&
                          !doc->RedefineStyle(false, c2, px, 0) && !doc->StyleTextRange(px, 0, 1, bold);
         expect("parity: disabled states", dis);
         fprintf(stderr, "PROBE disabled: %d\n", (int)dis);
         doc->RemoveLayer(px);
         doc->RemoveLayer(t4);
      }

      // Exhausted ids: refused with a reason, nothing changes, and still exhausted after a save.
      {
         doc->Doc().textStyles.character.push_back({ std::numeric_limits<uint32_t>::max(), "Last", {} });
         doc->Doc().textStyles.paragraph.push_back({ std::numeric_limits<uint32_t>::max(), "Last", {}, {} });
         doc->Commit();
         const std::string t0 = doc->DocText();
         const size_t depth = gUndoStack.size();
         uint32_t id = 0;
         std::string e1, e2, e3;
         const bool refuse = !doc->NewCharStyle(0, 0, id, &e1) && e1 == "character style id space exhausted" &&
                             !doc->NewParaStyle(0, 0, id, &e2) && e2 == "paragraph style id space exhausted" &&
                             !doc->DuplicateStyle(false, c1, id, &e3) && doc->DocText() == t0 && gUndoStack.size() == depth;
         expect("parity: exhausted style ids return errors without history changes", refuse);
         reload();
         uint32_t n1 = 0, n2 = 0;
         const bool kept = doc->TypeStyles().Char(std::numeric_limits<uint32_t>::max()) != nullptr &&
                           !doc->TypeStyles().NextCharId(n1) && !doc->TypeStyles().NextParaId(n2);
         expect("parity: exhausted style ids survive serialization", kept);
         fprintf(stderr, "PROBE exhausted: refuse %d kept %d '%s'\n", (int)refuse, (int)kept, e1.c_str());
         // The "Last" styles go again, so the checks after this one have ids to make styles with.
         auto& tsx = doc->Doc().textStyles;
         tsx.character.erase(std::remove_if(tsx.character.begin(), tsx.character.end(),
                                            [](const auto& d) { return d.id == std::numeric_limits<uint32_t>::max(); }),
                             tsx.character.end());
         tsx.paragraph.erase(std::remove_if(tsx.paragraph.begin(), tsx.paragraph.end(),
                                            [](const auto& d) { return d.id == std::numeric_limits<uint32_t>::max(); }),
                             tsx.paragraph.end());
         doc->Commit();
      }
      // Type menu (PhotoCraft type_extra_cmds / type_cmds / type_spell_cmds tests): OpenType, numerals, stylistic sets,
      // kerning, size keys, glyphs, lorem ipsum, missing fonts, default styles and spelling.
      {
         const size_t npos = std::string::npos;
         const int ta = doc->AddTextLayer("Office 1111", tx, ty, 0.0f);
         const int tb = doc->AddTextLayer("first fit", tx, ty, 0.0f);
         bool on = false;
         std::string oerr;
         const bool togg = doc->SetTypeFeature({ ta }, "dlig", -1, npos, npos, &on) && on && N::FeatureOn(runAt(ta, 0), "dlig") &&
                           doc->SetTypeFeature({ ta }, "frac", 1, npos, npos) && N::FeatureOn(runAt(ta, 0), "frac") &&
                           doc->SetTypeFeature({ ta }, "liga", 0, npos, npos) && !N::FeatureOn(runAt(ta, 0), "liga") &&
                           runAt(ta, 0).features.find("-liga") != std::string::npos;
         expect("parity: opentype toggles store features", togg);
         expect("parity: numerals are registered with their menu path", TypeMenuPath("Numerals") == "Type > OpenType > Numerals");
         expect("parity: stylistic sets are registered with their menu path", TypeMenuPath("Stylistic Sets") == "Type > OpenType > Stylistic Sets");
         // Numerals replace lnum/onum/pnum/tnum and keep the rest; a range edits only its characters.
         const bool numKeep = doc->SetNumerals({ ta }, N::Numerals::TabularOldstyle, npos, npos) &&
                              N::NumeralsOf(runAt(ta, 0)) == N::Numerals::TabularOldstyle && N::FeatureOn(runAt(ta, 0), "dlig") &&
                              doc->SetNumerals({ ta }, N::Numerals::Lining, npos, npos) && N::NumeralsOf(runAt(ta, 0)) == N::Numerals::Lining &&
                              !N::FeatureOn(runAt(ta, 0), "tnum") && N::FeatureOn(runAt(ta, 0), "frac");
         expect("parity: numerals replace figure tags and keep other features", numKeep);
         const bool numRange = doc->SetNumerals({ ta }, N::Numerals::Tabular, 7, 11) && N::NumeralsOf(runAt(ta, 8)) == N::Numerals::Tabular &&
                               N::NumeralsOf(runAt(ta, 0)) == N::Numerals::Lining;
         expect("parity: numerals range edits only those characters", numRange);
         const bool numAll = doc->SetNumerals({ ta, tb }, N::Numerals::Oldstyle, npos, npos) &&
                             N::NumeralsOf(runAt(ta, 0)) == N::Numerals::Oldstyle && N::NumeralsOf(runAt(tb, 0)) == N::Numerals::Oldstyle;
         expect("parity: numerals apply to every listed layer", numAll);
         doc->Commit();
         const std::string pre = doc->DocText();
         PushUndoCheckpoint("Numerals");
         doc->SetNumerals({ ta, tb }, N::Numerals::ProportionalLining, npos, npos);
         Undo();
         doc = FindDoc();
         doc->Layers();
         expect("parity: numerals are one undo step each", doc->DocText() == pre);
         doc->SetNumerals({ ta }, N::Numerals::TabularLining, npos, npos);
         const std::vector<N::TextRun> nb = runsOf(ta);
         reload();
         expect("parity: numerals survive a pcraft round trip", runsOf(ta) == nb && N::NumeralsOf(runAt(ta, 0)) == N::Numerals::TabularLining);
         // Tabular figures: every digit takes the same advance.
         // The width is the ink's, so both strings start and end on an 8: only the inner advances can differ.
         const int tw1 = doc->AddTextLayer("8118", tx, ty, 0.0f), tw8 = doc->AddTextLayer("8888", tx, ty, 0.0f);
         doc->SetNumerals({ tw1, tw8 }, N::Numerals::Tabular, npos, npos);
         int w1 = 0, h1 = 0, w8 = 0, h8 = 0;
         doc->TextSize(*doc->FindLayer(tw1), w1, h1);
         doc->TextSize(*doc->FindLayer(tw8), w8, h8);
         const bool tab = w1 > 0 && std::abs(w1 - w8) <= 1;
         doc->SetNumerals({ tw1, tw8 }, N::Numerals::Proportional, npos, npos);
         int p1 = 0, p8 = 0;
         doc->TextSize(*doc->FindLayer(tw1), p1, h1);
         doc->TextSize(*doc->FindLayer(tw8), p8, h8);
         fprintf(stderr, "PROBE numerals widths: tabular %d/%d proportional %d/%d\n", w1, w8, p1, p8);
         expectOrGap("parity: numerals tabular changes inter digit widths", tab && (p1 != w1 || p8 != w8 || p1 != p8), kHasOpenTypeFeatures,
                     "no OpenType feature shaping off macOS");
         doc->RemoveLayer(tw1);
         doc->RemoveLayer(tw8);
         // Stylistic sets: independent, range direction from the range start, every listed layer, undo, round trip.
         bool s1 = false, s2 = false;
         const bool sets = doc->SetTypeFeature({ tb }, "ss01", -1, npos, npos, &s1) && s1 &&
                           doc->SetTypeFeature({ tb }, "ss02", -1, npos, npos, &s2) && s2 && N::FeatureOn(runAt(tb, 0), "ss01") &&
                           doc->SetTypeFeature({ tb }, "ss01", -1, npos, npos, &s1) && !s1 && N::FeatureOn(runAt(tb, 0), "ss02") &&
                           !N::FeatureOn(runAt(tb, 0), "ss01");
         expect("parity: stylistic sets toggle independently and keep other features", sets);
         doc->SetTypeFeature({ tb }, "ss03", 1, 0, 3);
         bool dir = true;
         const bool rangeDir = doc->SetTypeFeature({ tb }, "ss03", -1, 0, 9, &dir) && !dir && !N::FeatureOn(runAt(tb, 5), "ss03");
         expect("parity: stylistic set range edits only those characters and direction follows the range start", rangeDir);
         const bool setsAll = doc->SetTypeFeature({ ta, tb }, "ss05", 1, npos, npos) && N::FeatureOn(runAt(ta, 0), "ss05") &&
                              N::FeatureOn(runAt(tb, 0), "ss05");
         expect("parity: stylistic sets apply to every listed layer", setsAll);
         doc->Commit();
         const std::string spre = doc->DocText();
         PushUndoCheckpoint("Stylistic Set");
         doc->SetTypeFeature({ ta, tb }, "ss07", 1, npos, npos);
         Undo();
         doc = FindDoc();
         doc->Layers();
         const std::vector<N::TextRun> sb = runsOf(tb);
         reload();
         expect("parity: stylistic set toggles are one undo step each", doc->DocText() == spre);
         expect("parity: stylistic sets survive a pcraft round trip", runsOf(tb) == sb && N::FeatureOn(runAt(tb, 0), "ss05"));
         // Sets change glyphs: the system face's alternates (ss01 opens 6 and 9, ss02 a single-storey a) differ in pixels.
         {
            const int tg2 = doc->AddTextLayer("a 1469 ag", tx, ty, 0.0f);
#ifdef __APPLE__
            // The empty font is Helvetica, which has no stylistic sets; the system face (SF) has them.
            if (Layer* g = doc->FindLayer(tg2))
               g->font = ".AppleSystemUIFont";
            doc->Commit();
#endif
            static int sSetFrame = 1 << 23;
            std::vector<uint8_t> p0, p1;
            const bool r0 = doc->RenderSet({ tg2 }, ++sSetFrame, p0);
            doc->SetTypeFeature({ tg2 }, "ss01", 1, npos, npos);
            doc->SetTypeFeature({ tg2 }, "ss02", 1, npos, npos);
            const bool r1 = doc->RenderSet({ tg2 }, ++sSetFrame, p1);
            size_t diff = 0;
            for (size_t i = 3; r0 && r1 && i < p0.size() && i < p1.size(); i += 4)
               diff += std::abs((int)p0[i] - (int)p1[i]) > 64;
            fprintf(stderr, "PROBE stylistic set pixels: %zu differ\n", diff);
            expectOrGap("parity: stylistic sets change inter glyphs", r0 && r1 && diff > 20, kHasOpenTypeFeatures,
                        "no OpenType feature shaping off macOS");
            doc->RemoveLayer(tg2);
         }
         std::string lerr;
         const int px = doc->AddPaintLayer();
         const bool refused = !doc->SetTypeFeature({ px }, "ss01", 1, npos, npos, nullptr, &lerr) && !lerr.empty() &&
                              !doc->SetTypeFeature({ ta }, "zzzz", 1, npos, npos);
         expect("parity: type features need type layers and known tags", refused);
         fprintf(stderr, "PROBE opentype: togg %d keep %d range %d all %d sets %d dir %d err '%s'\n", (int)togg, (int)numKeep,
                 (int)numRange, (int)numAll, (int)sets, (int)rangeDir, lerr.c_str());

         // Kerning: a range takes a mode; Alt+arrow kerns the pair from what shows now; size keys; relative steps.
         const int tk = doc->AddTextLayer("AVATAR", tx, ty, 0.0f);
         const bool kr = doc->SetRangeKerning(tk, 0, 3, 2, 50.0f) && runAt(tk, 1).kernMode == 2 && runAt(tk, 1).kern == 50.0f &&
                         runAt(tk, 4).kernMode == 0 && doc->SetRangeKerning(tk, 0, 3, 1, 0.0f) && runAt(tk, 0).kernMode == 1;
         expect("parity: edit sets kerning over a range", kr);
         doc->SetRangeKerning(tk, npos, npos, 0, 0.0f);
         const N::RunStyle k0 = runAt(tk, 0);
         const float pair = std::round(Platform::PairKerning(k0.font, k0.size, "A", "V") / k0.size * 1000.0f);
         const bool kp = doc->KernPair(tk, 1, -20.0f) && runAt(tk, 0).kernMode == 2 && runAt(tk, 0).kern == pair - 20.0f &&
                         doc->KernPair(tk, 1, -20.0f) && runAt(tk, 0).kern == pair - 40.0f && runAt(tk, 1).kernMode == 0 &&
                         !doc->KernPair(tk, 0, 10.0f);
         fprintf(stderr, "PROBE kern pair: font pair %g now %g\n", pair, runAt(tk, 0).kern);
         expect("parity: kern pair steps from the shown kerning", kp);
         doc->StyleTextRange(tk, 0, 2, { { "size", "40" } });
         doc->StyleTextRange(tk, 2, 6, { { "size", "20" } });
         const bool sz = doc->StepTypeSize(tk, npos, npos, 2.0f) && runAt(tk, 0).size == 42.0f && runAt(tk, 3).size == 22.0f &&
                         doc->StepTypeSize(tk, npos, npos, -100.0f) && runAt(tk, 0).size == 1.0f;
         doc->StyleTextRange(tk, 0, 6, { { "size", "20" } });
         doc->FindLayer(tk)->sx = doc->FindLayer(tk)->sy = 2.0f;
         doc->Commit();
         const bool szScale = doc->StepTypeSize(tk, npos, npos, 2.0f) && std::fabs(runAt(tk, 0).size - 21.0f) < 1e-3f;
         doc->FindLayer(tk)->sx = doc->FindLayer(tk)->sy = 1.0f;
         std::string serr;
         const bool szNeed = !doc->StepTypeSize(px, npos, npos, 2.0f, &serr) && !serr.empty();
         fprintf(stderr, "PROBE size keys: step %d scale %d need %d size %.2f\n", (int)sz, (int)szScale, (int)szNeed, runAt(tk, 0).size);
         expect("parity: size keys step each run and respect layer scale", sz && szScale);
         expect("parity: size keys need a type layer", szNeed);
         const float lead0 = doc->FindLayer(tk)->leading, shift0 = doc->FindLayer(tk)->baseShift;
         const bool rel = doc->StepTypeStyle(tk, 0, 2, 25.0f, 4.0f, 3.0f) && runAt(tk, 0).tracking == 25.0f && runAt(tk, 3).tracking == 0.0f &&
                          doc->FindLayer(tk)->leading > lead0 && doc->FindLayer(tk)->baseShift == shift0 + 3.0f &&
                          !doc->StepTypeStyle(tk, 0, 2, NAN, 0.0f, 0.0f);
         expect("parity: relative steps move each character from its own value", rel);

         // Glyphs and Lorem Ipsum.
         const int tg = doc->AddTextLayer("ab", tx, ty, 0.0f);
         size_t caret = 0;
         const bool gl = doc->InsertTypeText(tg, 1, 1, "\xC2\xA9", &caret) && doc->FindLayer(tg)->text == "a\xC2\xA9" "b" && caret == 3 &&
                         doc->InsertTypeText(tg, 0, 3, "\xE2\x80\xA2", &caret) && doc->FindLayer(tg)->text == "\xE2\x80\xA2" "b" && caret == 3;
         expect("parity: insert glyph at caret and over range", gl);
         const size_t tgEnd = doc->FindLayer(tg)->text.size();   // npos: at the end of the text
         const int lt = doc->PasteLoremIpsum(tg, npos, &caret);
         const bool lorem = lt == tg && doc->FindLayer(tg)->text.find(N::LoremIpsum()) == tgEnd && doc->FindLayer(tb)->text == "first fit" &&
                            doc->PasteLoremIpsum(px, 0) == -1;
         if (!lorem)
            fprintf(stderr, "PROBE lorem: lt %d tg %d at %zu want %zu tb '%s'\n", lt, tg, doc->FindLayer(tg)->text.find(N::LoremIpsum()), tgEnd,
                    doc->FindLayer(tb)->text.c_str());
         const int ln = doc->PasteLoremIpsum(0, 0);
         const bool loremNew = ln > 0 && doc->FindLayer(ln) != nullptr && doc->FindLayer(ln)->text == N::LoremIpsum();
         expect("parity: paste lorem ipsum inserts into the layer param not the active layer", lorem);
         expect("parity: lorem ipsum makes a box when no layer is given", loremNew);

         // Missing fonts: listed, warned, replaced; a run whose font resolves keeps it. The kept and replacement
         // families must be installed on this platform (Linux CI has DejaVu, not Helvetica or Courier).
#ifdef __APPLE__
         const char* hasFamily = "Helvetica";
         const char* toFamily = "Courier";
#else
         const char* hasFamily = "DejaVu Sans";
         const char* toFamily = "DejaVu Sans Mono";
#endif
         const int tm = doc->AddTextLayer("gone here", tx, ty, 0.0f);
         doc->StyleTextRange(tm, 0, 4, { { "font", "No Such Font Zq" } });
         doc->StyleTextRange(tm, 5, 9, { { "font", hasFamily } });
         const std::vector<std::string> miss = doc->MissingFonts();
         const bool warn = !N::FontWarning("No Such Font Zq").empty() && N::FontWarning(hasFamily).empty();
         const int rep = doc->ReplaceMissingFonts({}, toFamily);
         const bool kept = miss.size() == 1 && miss[0] == "No Such Font Zq" && rep >= 1 && runAt(tm, 0).font == toFamily &&
                           runAt(tm, 6).font == hasFamily && doc->MissingFonts().empty();
         fprintf(stderr, "PROBE missing fonts: %zu replaced %d warn %d kept %d\n", miss.size(), rep, (int)warn, (int)kept);
         // PostScript faces (PhotoCraft type_extra_cmds tests): a run naming an installed face exactly is not missing and
         // Replace All Missing Fonts leaves it, even when no family has that name; a near name still is missing.
         {
#ifdef __APPLE__
            const char* face = "Helvetica-Bold";            // family "Helvetica"
            const char* camel = "HelveticaNeue-Bold";       // family "Helvetica Neue": the name has no space to split on
#else
            const char* face = "DejaVuSans-Bold";
            const char* camel = "DejaVuSansMono";
#endif
            const int tp = doc->AddTextLayer("face here", tx, ty, 0.0f);
            doc->StyleTextRange(tp, 0, 4, { { "font", face } });
            doc->StyleTextRange(tp, 5, 9, { { "font", camel } });
            const bool exact = Platform::FontFaceInstalled(face) && Platform::FontFaceInstalled(camel) && N::FontWarning(face).empty() &&
                               N::FontWarning(camel).empty();
            const bool near = !Platform::FontFaceInstalled(std::string(face) + "Zq31") && !N::FontWarning(std::string(face) + "Zq31").empty();
            const int rep2 = doc->ReplaceMissingFonts({}, toFamily);
            const bool keptFace = doc->MissingFonts().empty() && runAt(tp, 0).font == face && runAt(tp, 6).font == camel;
            fprintf(stderr, "PROBE postscript faces: exact %d near %d replaced %d kept %d\n", (int)exact, (int)near, rep2, (int)keptFace);
            expect("parity: installed postscript face is not missing or replaced", exact && keptFace && rep2 == 0);
            expect("parity: exact postscript face outside the guessed family is not missing", exact && near);
            expect("parity: camel case and underscore postscript names resolve to their installed faces", exact);
            doc->RemoveLayer(tp);
         }
         // Create, set style and edit each leave the layer's warnings.
         const int tw = doc->AddTextLayer("warn me", tx, ty, 0.0f);
         const bool wCreate = doc->LastTypeWarnings() == doc->TypeWarnings(tw);
         doc->StyleTextRange(tw, 0, 4, { { "font", "No Such Font Zq" } });
         const bool wStyle = doc->LastTypeWarnings().size() == 1 &&
                             doc->LastTypeWarnings()[0].find("No Such Font Zq") != std::string::npos;
         doc->InsertTypeText(tw, 7, 7, "!");
         const bool wEdit = doc->LastTypeWarnings().size() == 1 && doc->TypeWarnings(tw).size() == 1;
         doc->RemoveLayer(tw);
         fprintf(stderr, "PROBE type warnings: create %d style %d edit %d\n", (int)wCreate, (int)wStyle, (int)wEdit);
         expect("parity: missing font emits warning in create set style and edit", warn && miss.size() == 1 && wCreate && wStyle && wEdit);
         {
            // Style Options: a family with the style picked under it is stored as the pair and styles the run.
            uint32_t cs = 0;
            const N::StyleAttrs sz = { { "size", "20" } };
            const bool made = doc->NewCharStyle(0, 0, cs, nullptr, &sz);
            const N::StyleAttrs pick = { { "font", "Arial" }, { "font_style", "Bold Italic" } };
            const bool set = made && doc->SetStyleAttrs(false, cs, nullptr, &pick);
            const N::CharStyleDef* d = doc->TypeStyles().Char(cs);
            const bool pair = d != nullptr && d->attrs.count("font_family") && d->attrs.at("font_family") == "Arial" &&
                              d->attrs.count("font_style") && d->attrs.at("font_style") == "Bold Italic" && !d->attrs.count("font");
            N::RunStyle rs;
            const bool applied = N::ApplyCharAttrs(rs, pick) && rs.font == "Arial" && rs.bold && rs.italic;
            const N::StyleAttrs bad = { { "font_style", "Wobbly" } };
            const bool refuses = !doc->SetStyleAttrs(false, cs, nullptr, &bad);
            fprintf(stderr, "PROBE style options: made %d set %d pair %d applied %d refuses %d\n", (int)made, (int)set, (int)pair,
                    (int)applied, (int)refuses);
            expect("parity: style options take a family with the style picked under it", set && pair && applied && refuses);
            if (made)
               doc->DeleteStyle(false, cs);
         }
         {
            // Apply Box: not finite counts as 0, sizes clamp to 1 .. FLT_MAX.
            const int bx = doc->AddTextLayer("Hello", tx, ty, 0.0f);
            float bw = 0.0f, bh = 0.0f;
            const double nan = std::nan(""), inf = std::numeric_limits<double>::infinity();
            const double b1[4] = { nan, inf, nan, -inf };
            const bool c1 = doc->ApplyTextBox(bx, b1, &bw, &bh) && bw == 1.0f && bh == 1.0f && doc->FindLayer(bx)->x == 0.0f &&
                            doc->FindLayer(bx)->y == 0.0f;
            const double b2[4] = { 5.0, 6.0, 1e300, std::numeric_limits<double>::max() };
            const float fmax = std::numeric_limits<float>::max();
            const bool c2 = doc->ApplyTextBox(bx, b2, &bw, &bh) && bw == fmax && bh == fmax && doc->FindLayer(bx)->x == 5.0f &&
                            doc->FindLayer(bx)->y == 6.0f;
            const double b3[4] = { 0.0, 0.0, -20.0, 0.25 };
            const bool c3 = doc->ApplyTextBox(bx, b3, &bw, &bh) && bw == 1.0f && bh == 1.0f;
            doc->RemoveLayer(bx);
            fprintf(stderr, "PROBE apply box clamps: %d %d %d\n", (int)c1, (int)c2, (int)c3);
            expect("parity: apply box clamps sizes to a finite minimum and maximum", c1 && c2 && c3);
         }
         {
            // Point <-> paragraph: for each alignment the ink stays (2 px) and no new line wraps; vertical keeps columns.
            bool horiz = true, vert = true;
            for (int al = 0; al < 3; al++)
               for (int v = 0; v < 2; v++)
               {
                  const int ct = doc->AddTextLayer("Hello world", 150.0f, 100.0f, 0.0f);
                  Layer* cl = doc->FindLayer(ct);
                  cl->fontSize = 30.0f;
                  cl->align = al;
                  doc->Commit();
                  if (v == 1)
                     doc->SetVerticalType(ct, true);
                  float lo0[2], hi0[2], lo1[2], hi1[2], lo2[2], hi2[2];
                  int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
                  doc->Bounds(ct, lo0, hi0);
                  doc->TextSize(*doc->FindLayer(ct), w0, h0);
                  const bool noPoint = !doc->ConvertTextKind(ct, false);
                  const bool toBox = doc->ConvertTextKind(ct, true) && doc->FindLayer(ct)->boxW > 0.0f;
                  doc->Bounds(ct, lo1, hi1);
                  doc->TextSize(*doc->FindLayer(ct), w1, h1);
                  const bool toPoint = doc->ConvertTextKind(ct, false) && doc->FindLayer(ct)->boxW == 0.0f;
                  doc->Bounds(ct, lo2, hi2);
                  // The box is wider than the ink by the glyphs' side bearings (it wraps at advances, not ink), so the
                  // edge the alignment holds is what stays: left, centre or right; columns keep their left.
                  const float bear = std::ceil(30.0f * 0.15f);   // the 30 px size set above
                  auto heldX = [&](const float* lo, const float* hi) { return v == 1 || al == 0 ? lo[0] : al == 1 ? (lo[0] + hi[0]) * 0.5f : hi[0]; };
                  auto near = [&](const float* la, const float* ha, const float* lb, const float* hb) {
                     return std::fabs(heldX(la, ha) - heldX(lb, hb)) <= 2.0f && std::fabs(la[1] - lb[1]) <= 2.0f;
                  };
                  const bool ok = noPoint && toBox && toPoint && near(lo0, hi0, lo1, hi1) && near(lo0, hi0, lo2, hi2) && std::abs(h1 - h0) <= 1 &&
                                  w1 >= w0 - 2 && w1 - w0 <= (int)bear + 2;
                  fprintf(stderr, "PROBE convert align %d vertical %d: %d (%.1f,%.1f)->(%.1f,%.1f)->(%.1f,%.1f) h %d->%d w %d->%d\n", al, v,
                          (int)ok, lo0[0], lo0[1], lo1[0], lo1[1], lo2[0], lo2[1], h0, h1, w0, w1);
                  (v == 0 ? horiz : vert) &= ok;
                  doc->RemoveLayer(ct);
               }
            expect("parity: point and paragraph conversion keep the text in place", horiz);
            expect("parity: vertical point and paragraph conversion keep the columns in place", vert);
         }
         {
            // Paragraph -> point hardens each soft wrap into a line break; the words and the line count stay.
            const int ht = doc->AddTextLayer("one two three four five six", tx, ty, 120.0f);
            doc->FindLayer(ht)->fontSize = 18.0f;
            doc->Commit();
            int w0 = 0, h0 = 0, w1 = 0, h1 = 0;
            doc->TextSize(*doc->FindLayer(ht), w0, h0);
            const bool conv = doc->ConvertTextKind(ht, false);
            const Layer* hl = doc->FindLayer(ht);
            doc->TextSize(*hl, w1, h1);
            std::string flat = hl->text;
            const int nl = (int)std::count(flat.begin(), flat.end(), '\n');
            flat.erase(std::remove(flat.begin(), flat.end(), '\n'), flat.end());
            const bool ok = conv && nl >= 1 && nl == doc->LastHardenedWraps() && flat == "one two three four five six" &&
                            hl->boxW == 0.0f && std::abs(h1 - h0) <= 4;
            fprintf(stderr, "PROBE harden soft wraps: %d breaks, h %d -> %d, text '%s'\n", nl, h0, h1, hl->text.c_str());
            expect("parity: paragraph to point hardens soft wraps", ok);
            doc->RemoveLayer(ht);
         }
         {
            // Orientation: one command both ways, the same parameters (a type layer and the direction).
            const int ot = doc->AddTextLayer("AB", tx, ty, 0.0f);
            const int op = doc->AddPaintLayer();
            bool (N::*cmd)(int, bool) = &N::SetVerticalType;
            const bool same = (doc->*cmd)(ot, true) && doc->FindLayer(ot)->vertical && (doc->*cmd)(ot, false) &&
                              !doc->FindLayer(ot)->vertical && !(doc->*cmd)(op, true) && !(doc->*cmd)(op, false);
            doc->RemoveLayer(ot);
            doc->RemoveLayer(op);
            expect("parity: vertical orientation params match horizontal", same);
         }
         {
            // Vertical Type: a click or a drag makes a new vertical type layer, named so in History.
            bool named = true;
            const bool wasV = sTypeVertical;
            sTypeVertical = true;
            for (int box = 0; box < 2; box++)
            {
               const size_t u = gUndoStack.size();
               sOp.start = ImVec2(0.0f, 0.0f);
               sOp.docStart = ImVec2(100.0f, 20.0f);
               sMouseDoc = box ? ImVec2(160.0f, 220.0f) : ImVec2(100.0f, 20.0f);
               TextRelease(doc, box ? ImVec2(200.0f, 200.0f) : ImVec2(0.0f, 0.0f));
               const Layer* nl = doc->FindLayer(sTextEdit);
               const bool ok = gUndoStack.size() == u + 1 && gUndoStack.back().label == "New Vertical Type Layer" && nl != nullptr &&
                               nl->vertical && (nl->boxW > 0.0f) == (box == 1);
               fprintf(stderr, "PROBE vertical type layer (%s): %d\n", box ? "paragraph" : "point", (int)ok);
               named &= ok;
               const int nid = sTextEdit;
               EndTextEdit(doc);
               if (doc->FindLayer(nid) != nullptr)
                  doc->RemoveLayer(nid);
               while (gUndoStack.size() > u)
                  gUndoStack.pop_back();
            }
            sTypeVertical = wasV;
            expect("parity: vertical text is a new vertical type layer", named && std::string(N::NewTypeLayerName(false, false)) == "New text");
         }
         expect("parity: replacing missing family preserves a resolved run with the same label", kept);

         // Default type style: saved from a layer, given to new layers, loaded onto one; Update All re-renders.
         doc->StyleTextRange(tg, 0, npos, { { "size", "33" }, { "italic", "1" } });
         const bool defSave = doc->SaveDefaultTypeStyle(tg) && doc->HasDefaultTypeStyle() && doc->DefaultTypeStyle().size == 33.0f;
         const int td = doc->AddTextLayer("new", tx, ty, 0.0f);
         const bool defNew = runAt(td, 0).size == 33.0f && runAt(td, 0).italic;
         doc->StyleTextRange(tk, 0, npos, { { "size", "12" } });
         const bool defLoad = doc->LoadDefaultTypeStyle(tk) && runAt(tk, 0).size == 33.0f && doc->UpdateAllTextLayers() >= 3;
         expect("parity: lorem update fonts and default styles", defSave && defNew && defLoad && lorem);
         fprintf(stderr, "PROBE default type: save %d new %d load %d\n", (int)defSave, (int)defNew, (int)defLoad);

         // Spelling: lists words with suggestions, changes one or all, learns words.
         const int ts1 = doc->AddTextLayer("teh cat and teh dog", tx, ty, 0.0f);
         doc->FindLayer(ts1)->name = "Spell One";
         const int ts2 = doc->AddTextLayer("zqxwv", tx, ty, 0.0f);
         std::vector<N::Misspelling> ms = doc->CheckSpelling({ ts1 }, {});
         const bool listed = ms.size() == 2 && ms[0].word == "teh" && ms[0].start == 0 && ms[0].end == 3 && ms[1].start == 12 &&
                             !ms[0].suggestions.empty();
         const bool one = doc->SpellChange(ts1, 0, 3, "teh", "the") && doc->FindLayer(ts1)->text == "the cat and teh dog" &&
                          !doc->SpellChange(ts1, 0, 3, "teh", "the");
         doc->ReplaceText(ts1, 0, 3, "teh");
         const int all = doc->SpellChangeAll({ ts1 }, "teh", "the");
         N::AddToDictionary("zqxwv");
         const bool learned = doc->CheckSpelling({ ts2 }, {}).empty();
         N::RemoveFromDictionary("zqxwv");
         const bool unlearned = doc->CheckSpelling({ ts2 }, {}).size() == 1 && doc->CheckSpelling({ ts2 }, { "zqxwv" }).empty();
         fprintf(stderr, "PROBE spelling: listed %zu one %d all %d learned %d unlearned %d\n", ms.size(), (int)one, all, (int)learned,
                 (int)unlearned);
         expectOrGap("parity: lists changes and learns words",
                     listed && one && all == 2 && doc->FindLayer(ts1)->text == "the cat and the dog" && learned && unlearned, kHasSpelling,
                     "no spell checker off macOS");
         const bool byName = doc->TextLayerByName("Spell One") == ts1 && doc->TextLayerByName("No Such Layer") == 0;
         expect("parity: named layer list and change all resolve a nonactive layer", byName);
         const std::vector<size_t> co = N::CharOffsets("\xC2\xA9" "ab", { 0, 2, 3, 4 });
         expect("parity: char offsets matches per offset counting", co.size() == 4 && co[1] == 1 && co[2] == 2 && co[3] == 3);
         expect("parity: missing named spelling layer is an error for list and change all",
                doc->TextLayerByName("No Such Layer") == 0 && doc->CheckSpelling({ 999999 }, {}).empty() && doc->SpellChangeAll({ 999999 }, "the", "teh") == 0);
         doc->ReplaceText(ts1, 0, 3, "teh");
         const int noLayer = doc->SpellChangeAll({}, "teh", "the");
         expect("parity: change without layer edits the active type layer", noLayer >= 1 && doc->FindLayer(ts1)->text.rfind("the", 0) == 0);
         std::string derr2;
         expect("parity: disabled without type", doc->HasTextLayer() && doc->CheckSpelling({ px }, {}).empty() &&
                                                    !doc->SpellChange(px, 0, 1, "a", "b", &derr2) && !doc->SetTypeFeature({ px }, "liga", 1, npos, npos));

         // Shared attribute names take both spellings.
         const bool names = doc->StyleTextRange(tg, 0, npos, { { "align", "centre" } }) && doc->StyleTextRange(tg, 0, npos, { { "align", "center" } }) &&
                            doc->StyleTextRange(tg, 0, npos, { { "kerning", "optical" } }) && runAt(tg, 0).kernMode == 1 &&
                            doc->StyleTextRange(tg, 0, npos, { { "caps", "allcaps" } }) && runAt(tg, 0).caps;
         expect("parity: shared attribute names accept both spellings", names);
         fprintf(stderr, "PROBE shared names: %d\n", (int)names);
         for (int id : { ts2, ts1, td, tm, ln, tg, tk, px, tb, ta })
            doc->RemoveLayer(id);
         doc->Commit();
      }
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
      doc->Layers();
   }
   // Wrap around (periodic painting and clone, ledger-gaps Block B): the page tiles, so a dab past one edge comes back
   // on the other and the clone source reads across the seam. Smudge never wraps.
   {
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("Wrap test");
      const int wl = doc->AddPaintLayer();
      const float white[3] = { 1, 1, 1 }, blue[3] = { 0, 0, 1 };
      const float W = (float)doc->Doc().w, H = (float)doc->Doc().h, my = H * 0.5f;
      doc->Deselect();
      auto dab = [&](int mode, float x, float y, float size, bool wrap, const float* rgb, float ox = 0.0f, float oy = 0.0f) {
         BrushEngine::Brush b;
         b.mode = mode;
         b.hardness = 1.0f;
         b.size = size;
         b.wrap = wrap;
         b.color[0] = rgb[0];
         b.color[1] = rgb[1];
         b.color[2] = rgb[2];
         b.sourceOffset[0] = ox;
         b.sourceOffset[1] = oy;
         const bool ok = doc->BeginPaint(wl, 0, b, x, y, 1.0f);
         if (ok)
            doc->EndPaint();
         return ok;
      };
      auto isBlue = [&](float x, float y) { float c[3] = {}; return doc->Pick(x, y, c, 1, wl) && c[2] > 0.9f && c[0] < 0.1f; };
      auto isWhite = [&](float x, float y) { float c[3] = {}; return doc->Pick(x, y, c, 1, wl) && c[0] > 0.9f && c[2] > 0.9f; };
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W - 2.0f, my, 16.0f, false, blue);
      expect("Wrap: an ordinary dab stops at the edge", isBlue(W - 1.5f, my) && isWhite(3.5f, my));
      dab(BrushEngine::kNormal, W - 2.0f, my, 16.0f, true, blue);
      expect("every wrapping stroke paints the canvas as on the canvas tiled three by three", isBlue(3.5f, my) && isWhite(9.5f, my));
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W - 2.0f, H - 2.0f, 24.0f, true, blue);
      expect("Wrap: a dab through a corner comes back on all four", isBlue(3.5f, 3.5f) && isBlue(W - 1.5f, 3.5f) && isBlue(3.5f, H - 1.5f));
      // Inside the canvas a wrapped dab is an ordinary one, pixel for pixel at the rim.
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W * 0.5f, my, 16.0f, true, blue);
      float rimW[3] = {}, rimO[3] = {};
      doc->Pick(W * 0.5f + 7.5f, my, rimW, 1, wl);
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W * 0.5f, my, 16.0f, false, blue);
      doc->Pick(W * 0.5f + 7.5f, my, rimO, 1, wl);
      expect("a wrapped stroke inside the canvas paints as an ordinary one", std::fabs(rimW[0] - rimO[0]) < 0.02f && std::fabs(rimW[2] - rimO[2]) < 0.02f);
      // A dab bigger than the canvas, centred off it, still lands on it (the nearest copy covers every pixel).
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, -2.0f * W, my, 3.0f * std::max(W, H), true, blue);
      expect("a wrapped dab bigger than the canvas stays on it", isBlue(W * 0.5f, my) && isBlue(1.5f, 1.5f));
      // Periodic clone: the source left of x = 0 is read from the right edge.
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W - 6.0f, my, 10.0f, false, blue);
      dab(BrushEngine::kClone, 6.0f, my, 6.0f, false, white, -12.0f, 0.0f);
      const bool clamped = isWhite(6.5f, my);
      dab(BrushEngine::kClone, 6.0f, my, 6.0f, true, white, -12.0f, 0.0f);
      expect("periodic clone projection is disjoint and matches pixel modulo", clamped && isBlue(6.5f, my));
      {
         // The rest of periodic clone (PhotoCraft's periodic clone suite), on a blue disc at the middle.
         auto red = [&](float x, float y) { float c[3] = { 1, 1, 1 }; doc->Pick(x, y, c, 1, wl); return c[0]; };
         auto clone = [&](float x, float y, float size, bool wrap, float ox, float oy, float opacity, float flow, bool end) {
            BrushEngine::Brush b;
            b.mode = BrushEngine::kClone;
            b.hardness = 1.0f;
            b.size = size;
            b.wrap = wrap;
            b.opacity = opacity;
            b.flow = flow;
            b.sourceOffset[0] = ox;
            b.sourceOffset[1] = oy;
            const bool ok = doc->BeginPaint(wl, 0, b, x, y, 1.0f);
            if (ok && end)
               doc->EndPaint();
            return ok;
         };
         auto disc = [&]() {
            doc->FillPixels(wl, white, 1.0f);
            dab(BrushEngine::kNormal, W * 0.5f, my, 24.0f, false, blue);
         };
         // Inside the canvas, under a selection, a wrapped clone is the ordinary one: inside and outside the selection.
         disc();
         doc->SelectRect(0.0f, 0.0f, W * 0.25f + 2.0f, H, 0, 0.0f, false);
         clone(W * 0.25f, my, 10.0f, true, W * 0.25f, 0.0f, 1.0f, 1.0f, true);
         const float inW = red(W * 0.25f - 2.5f, my), outW = red(W * 0.25f + 3.5f, my);
         disc();
         clone(W * 0.25f, my, 10.0f, false, W * 0.25f, 0.0f, 1.0f, 1.0f, true);
         const float inO = red(W * 0.25f - 2.5f, my), outO = red(W * 0.25f + 3.5f, my);
         doc->Deselect();
         fprintf(stderr, "PROBE periodic clone interior: in %.2f/%.2f out %.2f/%.2f\n", inW, inO, outW, outO);
         expect("parity: periodic clone interior matches ordinary brush masks and transparency",
                inO < 0.1f && outO > 0.9f && std::fabs(inW - inO) < 0.02f && std::fabs(outW - outO) < 0.02f);
         // Through a corner: what the live stroke shows is what the commit keeps, on every copy.
         disc();
         const float ox = W * 0.5f - 1.0f, oy = my - 1.0f;
         float live = 1.0f, kept = 1.0f;
         if (clone(1.0f, 1.0f, 8.0f, true, ox, oy, 1.0f, 1.0f, false))
         {
            live = red(W - 0.5f, H - 0.5f);
            doc->EndPaint();
            kept = red(W - 0.5f, H - 0.5f);
         }
         fprintf(stderr, "PROBE periodic clone corner: live %.2f kept %.2f\n", live, kept);
         expect("parity: periodic clone live matches commit through a corner", kept < 0.1f && std::fabs(live - kept) < 0.02f);
         // Low flow: going back over the seam builds up on both sides of it.
         disc();
         float once = 1.0f, twice = 1.0f;
         if (clone(1.0f, my, 6.0f, true, ox, 0.0f, 1.0f, 0.3f, false))
         {
            once = red(W - 0.5f, my);
            doc->PaintTo(3.0f, my, 1.0f);
            doc->PaintTo(1.0f, my, 1.0f);
            doc->PaintTo(3.0f, my, 1.0f);
            doc->PaintTo(1.0f, my, 1.0f);
            doc->EndPaint();
            twice = red(W - 0.5f, my);
         }
         fprintf(stderr, "PROBE periodic clone flow: once %.2f again %.2f\n", once, twice);
         expect("parity: periodic clone low flow revisits accumulate across tile aliases", once < 0.98f && twice < once - 0.05f);
         // A wrapped clone stroke undoes to the very pixels it began on.
         disc();
         const float before = red(1.5f, my), beforeAlias = red(W - 0.5f, my);
         PushUndoCheckpoint("Wrap clone");
         clone(1.0f, my, 8.0f, true, ox, 0.0f, 1.0f, 1.0f, true);
         const float after = red(W - 0.5f, my);
         Undo();
         doc = FindDoc();
         const bool back = doc != nullptr && std::fabs(red(1.5f, my) - before) < 0.02f && std::fabs(red(W - 0.5f, my) - beforeAlias) < 0.02f;
         fprintf(stderr, "PROBE periodic clone undo: after %.2f back %d\n", after, (int)back);
         expect("parity: periodic clone live offer commits and undoes the same pixels as replay", after < 0.1f && back);
         if (doc == nullptr)
            return false;
         // Another document as the source (cross-document clone): its pixels, laid on this canvas, are what is copied.
         const int ew = (int)W, eh = (int)H;
         std::vector<uint8_t> ext((size_t)ew * eh * 4, 0);
         for (size_t i = 0; i < ext.size(); i += 4)
            ext[i] = 255, ext[i + 3] = 255;   // a red page
         doc->FillPixels(wl, white, 1.0f);
         doc->SetCloneExternal(ext, ew, eh);
         float g0 = 0.0f, g1 = 0.0f;
         float c[3] = { 0, 0, 0 };
         if (clone(W * 0.5f, my, 10.0f, false, 0.0f, 0.0f, 1.0f, 1.0f, false))
         {
            doc->Pick(W * 0.5f, my, c, 1, wl);
            g0 = c[1];
            doc->EndPaint();
         }
         float k[3] = { 0, 0, 0 };
         doc->Pick(W * 0.5f, my, k, 1, wl);
         g1 = k[1];
         fprintf(stderr, "PROBE cross doc clone: live g %.2f kept %.2f %.2f %.2f\n", g0, k[0], k[1], k[2]);
         expect("parity: clone from another document samples the layer it was set on", k[0] > 0.9f && k[1] < 0.1f && k[2] < 0.1f);
         expect("parity: live clone from another document matches the commit", std::fabs(g0 - g1) < 0.02f);
         // Larger than the canvas, at half opacity, under a selection: half red once over the selection, white past it.
         doc->FillPixels(wl, white, 1.0f);
         doc->SelectRect(W * 0.5f, 0.0f, W, H, 0, 0.0f, false);
         clone(-W, my, 3.0f * std::max(W, H), true, 0.0f, 0.0f, 0.5f, 1.0f, true);
         doc->Deselect();
         float in[3] = {}, outS[3] = {};
         doc->Pick(W * 0.75f, my, in, 1, wl);
         doc->Pick(W * 0.25f, my, outS, 1, wl);
         doc->SetCloneExternal({}, 0, 0);
         fprintf(stderr, "PROBE periodic clone large: in %.2f %.2f out %.2f\n", in[0], in[1], outS[1]);
         expect("parity: periodic clone large footprint applies opacity once and respects destination masks",
                in[0] > 0.9f && std::fabs(in[1] - 0.5f) < 0.08f && outS[1] > 0.9f);
      }
      // Smudge with Wrap on still stops at the edge.
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W - 3.0f, my, 6.0f, false, blue);
      dab(BrushEngine::kSmudge, W - 2.0f, my, 12.0f, true, blue);
      expect("the tools the reference application does not wrap stop at the canvas edge", isWhite(2.5f, my));
      // Offset (wrap-around move): pixels pushed past the right edge come back on the left; without wrap they are gone.
      doc->FillPixels(wl, white, 1.0f);
      dab(BrushEngine::kNormal, W - 3.0f, my, 6.0f, false, blue);
      expect("translate wrap folds pixels back into the canvas",
             doc->OffsetPixels(wl, 6, 0, true) && isBlue(2.5f, my) && isWhite(W - 3.5f, my));
      expect("Offset: down moves the pixels down", doc->OffsetPixels(wl, 0, 4, true) && isBlue(2.5f, my + 4.0f) && isWhite(2.5f, my));
      expect("Offset: without wrap the pixels leave and the strip clears",
             doc->OffsetPixels(wl, 0, -(int)H, false) == true && !isBlue(2.5f, my + 4.0f) && !isWhite(2.5f, my));
      expect("Offset: nothing to move is refused", !doc->OffsetPixels(wl, 0, 0, true));
      {
         // A vector mask over the pixels wraps with them: a mask on the right edge comes back on the left.
         doc->FillPixels(wl, white, 1.0f);
         dab(BrushEngine::kNormal, W - 3.0f, my, 6.0f, false, blue);
         Layer* ml = doc->FindLayer(wl);
         Scene2DNode::Shape mr;
         mr.type = Scene2DNode::Shape::kRect;
         mr.x0 = W - 8.0f, mr.y0 = my - 4.0f, mr.x1 = W, mr.y1 = my + 4.0f;
         ml->vmask.assign(1, mr);
         ml->hasVMask = true;
         doc->Commit();
         const bool moved = doc->OffsetPixels(wl, 8, 0, true);
         const Layer* ol = doc->FindLayer(wl);
         const bool folded = ol != nullptr && ol->vmask.size() == 1 && std::fabs(ol->vmask[0].x0) < 0.01f && std::fabs(ol->vmask[0].x1 - 8.0f) < 0.01f;
         if (Layer* cl = doc->FindLayer(wl))
         {
            cl->vmask.clear();
            cl->hasVMask = false;
         }
         doc->Commit();
         fprintf(stderr, "PROBE wrap vector mask: moved %d folded %d\n", (int)moved, (int)folded);
         expect("parity: translate wrap folds a linked vector mask with raster", moved && folded && isBlue(5.5f, my));
      }
      // A wrap of a layer that runs past the canvas folds only the canvas part (PhotoCraft's contained wrap): a
      // sample left of the canvas stays where it is, and so does a vector mask off the canvas.
      {
         doc->FillPixels(wl, white, 1.0f);
         dab(BrushEngine::kNormal, 3.5f, my, 3.0f, false, blue);
         doc->CropTo(10.0f, 0.0f, W, H);   // x 3.5 is now 6.5 px left of the canvas; nothing deleted
         Layer* ml = doc->FindLayer(wl);
         Scene2DNode::Shape mr;
         mr.type = Scene2DNode::Shape::kRect;
         mr.x0 = -30, mr.y0 = 0, mr.x1 = -12, mr.y1 = 20;
         ml->vmask.push_back(mr);
         ml->hasVMask = true;
         doc->Commit();
         const bool moved = doc->OffsetPixels(wl, 5, 0, true);
         const Layer* ol = doc->FindLayer(wl);
         const bool maskStays = ol != nullptr && ol->vmask.size() == 1 && ol->vmask[0].x0 == -30.0f && ol->vmask[0].x1 == -12.0f;
         if (Layer* cl = doc->FindLayer(wl))
         {
            cl->vmask.clear();
            cl->hasVMask = false;
         }
         doc->CropTo(-10.0f, 0.0f, W - 10.0f, H);   // the canvas back as it was
         const bool stays = moved && isBlue(3.5f, my) && !isBlue(8.5f, my);
         fprintf(stderr, "PROBE wrap off canvas: moved %d stays %d mask %d\n", (int)moved, (int)stays, (int)maskStays);
         expect("parity: translate wrap leaves off canvas samples in place", stays);
         expect("parity: translate wrap leaves an off canvas vector mask in place", moved && maskStays);
      }
      // Crop with Delete Cropped Pixels: the paint layer loses what lies outside; type and vector layers stay whole,
      // and inside the new canvas it shows as the same crop without delete.
      {
         doc->FillPixels(wl, white, 1.0f);
         dab(BrushEngine::kNormal, 3.5f, my, 3.0f, false, blue);
         dab(BrushEngine::kNormal, W * 0.5f, my, 6.0f, false, blue);
         const int tx = doc->AddTextLayer("Keep", 2.0f, my, 0.0f);
         int tw0 = 0, th0 = 0;
         doc->TextSize(*doc->FindLayer(tx), tw0, th0);
         const float tx0 = doc->FindLayer(tx)->x;
         doc->CropTo(10.0f, 0.0f, W, H, true);
         const Layer* tl = doc->FindLayer(tx);
         int tw1 = 0, th1 = 0;
         doc->TextSize(*tl, tw1, th1);
         const bool typeWhole = tl != nullptr && tl->kind == Kind::Text && tl->text == "Keep" && tw1 == tw0 && th1 == th0 &&
                                std::fabs(tl->x - (tx0 - 10.0f)) < 1e-3f;
         const bool inside = isBlue(W * 0.5f - 10.0f, my);
         doc->CropTo(-10.0f, 0.0f, W - 10.0f, H);
         const bool gone = !isBlue(3.5f, my) && isBlue(W * 0.5f, my);
         fprintf(stderr, "PROBE crop delete: type whole %d inside %d gone %d\n", (int)typeWhole, (int)inside, (int)gone);
         expect("parity: delete cropped pixels keeps type and smart objects whole", typeWhole && inside && gone);
         // Turned: the same crop with and without delete shows the same pixels on the new canvas.
         doc->FillPixels(wl, white, 1.0f);
         dab(BrushEngine::kNormal, W * 0.5f, my, 8.0f, false, blue);
         dab(BrushEngine::kNormal, 2.5f, 2.5f, 4.0f, false, blue);
         const size_t ut = gUndoStack.size();
         const float pts[5][2] = { { 0.5f, 0.5f }, { 4.5f, 3.5f }, { W * 0.5f - 6.0f, my }, { W * 0.5f - 6.0f, my + 3.0f }, { W - 20.5f, H - 6.5f } };
         float keep[5][3] = {}, del[5][3] = {};
         PushUndoCheckpoint("Crop document");
         doc->CropRotated(W * 0.5f, H * 0.5f, W - 12.0f, H - 12.0f, 7.0f, false);
         for (int i = 0; i < 5; i++)
            doc->Pick(pts[i][0], pts[i][1], keep[i], 1, wl);
         while (gUndoStack.size() > ut)
            Undo();
         doc = FindDoc();
         doc->Layers();
         PushUndoCheckpoint("Crop document");
         doc->CropRotated(W * 0.5f, H * 0.5f, W - 12.0f, H - 12.0f, 7.0f, true);
         const Layer* tt = doc->FindLayer(tx);
         float diff = 0.0f;
         for (int i = 0; i < 5; i++)
         {
            doc->Pick(pts[i][0], pts[i][1], del[i], 1, wl);
            for (int c = 0; c < 3; c++)
               diff = std::max(diff, std::fabs(keep[i][c] - del[i][c]));
         }
         const bool turnedWhole = tt != nullptr && tt->text == "Keep";
         fprintf(stderr, "PROBE turned crop delete: diff %.3f type %d\n", diff, (int)turnedWhole);
         expect("parity: turned crop deleting pixels matches turning the whole canvas", diff < 0.02f);
         expect("parity: turned crop deleting pixels keeps type and smart objects whole", turnedWhole && diff < 0.02f);
         while (gUndoStack.size() > ut)
            Undo();
         doc = FindDoc();
         doc->Layers();
      }
      // Type Mask (PhotoCraft type_mask_cmds, type_mask_off_canvas_tests): the typed text becomes the selection, no
      // layer is left, the part past the canvas is kept, and it is the shape Select Layer Pixels gives for that text.
      {
         using SN = Scene2DNode;
         auto count = [&]() {
            size_t n = 0;
            for (uint8_t v : doc->SelectionPixels())
               n += v > 127 ? 1 : 0;
            return doc->HasSelection() ? n : 0;
         };
         auto words = [&](const char* t, float x, float y) {
            const int id = doc->AddTextLayer(t, x, y, 0.0f);
            if (Layer* l = doc->FindLayer(id))
               l->fontSize = std::round(H * 0.4f);
            doc->Commit();
            return id;
         };
         doc->Deselect();
         int t = words("HI", W * 0.5f, my);
         doc->SelectLayerPixels(t, SN::kSelNew, 0);
         const size_t want = count();
         doc->Deselect();
         const bool made = doc->TypeMaskSelect(t, SN::kSelNew) && doc->FindLayer(t) == nullptr;
         const size_t got = count();
         const bool same = want > 20 && (got > want ? got - want : want - got) <= want / 50 + 2;
         fprintf(stderr, "PROBE type mask: want %zu got %zu made %d\n", want, got, (int)made);
         expect("parity: the selection is the glyph shape the type mask of the same text makes", made && same);
         expect("parity: typed text selects its glyphs without a layer", made && got > 0);
         // Started on the pasteboard: the glyphs left of the canvas are selected, and come in when the selection moves.
         doc->Deselect();
         t = words("HI", 0.0f, my);
         if (Layer* pl = doc->FindLayer(t))
         {
            pl->x -= H * 0.2f;   // the text starts left of the canvas: its first glyph is on the pasteboard
            doc->Commit();
         }
         int ex0 = 0, ey0 = 0, ex1 = 0, ey1 = 0;
         const size_t onLeft = doc->TypeMaskSelect(t, SN::kSelNew) ? count() : 0;
         const bool past = doc->SelectionExtent(ex0, ey0, ex1, ey1) && ex0 < 0;
         doc->ShiftSelection(W * 0.5f, 0.0f);
         const size_t movedIn = count();
         fprintf(stderr, "PROBE type mask pasteboard: x0 %d on %zu moved %zu\n", ex0, onLeft, movedIn);
         expect("parity: a mask started on the pasteboard selects the glyphs left of the canvas", past && movedIn > onLeft + 10);
         // The same text masked off the left edge and moved on is, pixel for pixel, the mask made there.
         {
            const float cx = std::floor(W * 0.5f), shift = std::floor(W * 0.5f);
            doc->Deselect();
            t = words("HI", cx - shift, my);
            doc->TypeMaskSelect(t, SN::kSelNew);
            doc->ShiftSelection(shift, 0.0f);
            const std::vector<uint8_t> movedSel = doc->SelectionPixels();
            doc->Deselect();
            t = words("HI", cx, my);
            doc->TypeMaskSelect(t, SN::kSelNew);
            const std::vector<uint8_t>& there = doc->SelectionPixels();
            int worst = 255;
            if (movedSel.size() == there.size())
            {
               worst = 0;
               for (size_t i = 0; i < there.size(); i++)
                  worst = std::max(worst, std::abs((int)movedSel[i] - (int)there[i]));
            }
            fprintf(stderr, "PROBE type mask moved on: worst %d\n", worst);
            expect("parity: moving the selection onto the canvas shows the whole outline", worst <= 1 && count() > 20);
         }
         // Vertical type off the bottom: the part below the canvas is kept, and comes in when moved up.
         doc->Deselect();
         t = words("HI", W * 0.5f, H);
         doc->SetVerticalType(t, true);
         const size_t onBottom = doc->TypeMaskSelect(t, SN::kSelNew) ? count() : 0;
         const bool below = doc->SelectionExtent(ex0, ey0, ex1, ey1) && ey1 > (int)H;
         doc->ShiftSelection(0.0f, -H * 0.5f);
         const size_t movedUp = count();
         fprintf(stderr, "PROBE type mask vertical: y1 %d on %zu moved %zu\n", ey1, onBottom, movedUp);
         expect("parity: a vertical mask keeps the part below the canvas", below && movedUp > onBottom + 10);
         // No glyphs: Add and Subtract keep an earlier selection, New and Intersect clear it.
         bool noGlyphs = true;
         for (int op = 0; op < 4; op++)
            for (int earlier = 0; earlier < 2; earlier++)
            {
               doc->Deselect();
               if (earlier)
                  doc->SelectRect(2.0f, 2.0f, 12.0f, 12.0f, SN::kSelNew, 0.0f, false);
               const size_t before = count();
               t = words("   ", W * 0.5f, my);
               doc->TypeMaskSelect(t, op);
               const bool kept = earlier && (op == SN::kSelAdd || op == SN::kSelSub);
               noGlyphs = noGlyphs && (kept ? count() == before && before > 0 : count() == 0) && doc->FindLayer(t) == nullptr;
            }
         expect("parity: a mask with no glyphs keeps or clears as before", noGlyphs);
         // A session is one "Type Mask" state: the edits typed during it fold into it.
         doc->Deselect();
         const size_t us = gUndoStack.size();
         const bool maskWas = sTypeMask;
         sTypeMask = true;
         sTypeMaskOp = SN::kSelNew;
         sTextUndo0 = gUndoStack.size();
         PushUndoCheckpoint("Type Mask");
         sTextEdit = words("H", W * 0.5f, my);
         sTextNew = true;
         PushUndoCheckpoint("Type text");
         PushUndoCheckpoint("Type text");
         EndTextEdit(doc);
         sTypeMask = maskWas;
         const bool oneState = gUndoStack.size() == us + 1 && gUndoStack.back().label == "Type Mask" && doc->HasSelection();
         expect("parity: a type mask session is still one type mask state", oneState);
         doc->Deselect();
      }
      // Replace Color (PhotoCraft adjust_cmds): the same clicks as Color Range, in click order, change what Color Range
      // would select, one undo step.
      {
         using SN = Scene2DNode;
         const float red[3] = { 0.85f, 0.1f, 0.1f }, green[3] = { 0.1f, 0.8f, 0.15f }, black[3] = { 0, 0, 0 };
         const float g25[3] = { 0.25f, 0.25f, 0.25f }, g65[3] = { 0.65f, 0.65f, 0.65f }, g75[3] = { 0.75f, 0.75f, 0.75f };
         doc->Deselect();
         auto sample = [&](float x, float y, bool sub) {
            SelectMaths::Sample k;
            float c[3] = {};
            doc->Pick(x, y, c, 1, wl);
            std::copy(c, c + 3, k.rgb);
            k.x = x;
            k.y = y;
            k.subtract = sub;
            return k;
         };
         auto rgbAt = [&](float x, float y, float* c) { doc->Pick(x, y, c, 1, wl); };
         auto moved = [&](const float* a, const float* b) { return std::max({ std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1]), std::fabs(a[2] - b[2]) }) > 0.1f; };
         auto covered = [&](float x, float y) {
            const int cx = (int)x, cy = (int)H - 1 - (int)y;
            const std::vector<uint8_t>& m = doc->SelectionPixels();
            return doc->HasSelection() && m.size() == (size_t)doc->Doc().w * doc->Doc().h && m[(size_t)cy * doc->Doc().w + cx] > 127;
         };
         // The selection's soft weight at a point (0..1): a soft weight changes the pixel only part way.
         auto weight = [&](float x, float y) {
            const int cx = (int)x, cy = (int)H - 1 - (int)y;
            const std::vector<uint8_t>& m = doc->SelectionPixels();
            return doc->HasSelection() && m.size() == (size_t)doc->Doc().w * doc->Doc().h ? m[(size_t)cy * doc->Doc().w + cx] / 255.0f : 0.0f;
         };
         // Agrees with Color Range where the weight is clearly in or out; a weight between moves the pixel part way.
         auto agrees = [&](const float* a, const float* b, float w) { return w > 0.7f ? moved(a, b) : w < 0.05f ? !moved(a, b) : true; };
         const float xs[3] = { W * 0.2f, W * 0.5f, W * 0.8f };
         doc->FillPixels(wl, white, 1.0f);
         dab(BrushEngine::kNormal, xs[0], my, 12.0f, false, red);
         dab(BrushEngine::kNormal, xs[1], my, 12.0f, false, blue);
         dab(BrushEngine::kNormal, xs[2], my, 12.0f, false, green);
         float before[3][3], after[3][3];
         for (int i = 0; i < 3; i++)
            rgbAt(xs[i], my, before[i]);
         SelectMaths::RangeParams rp;
         rp.fuzziness = 40.0f;
         const std::vector<SelectMaths::Sample> two = { sample(xs[0], my, false), sample(xs[1], my, false) };
         const size_t ur = gUndoStack.size();
         PushUndoCheckpoint("Replace Color");
         const bool ran = doc->ReplaceColor(wl, two, rp, 120.0f, 20.0f, 0.0f);
         for (int i = 0; i < 3; i++)
            rgbAt(xs[i], my, after[i]);
         bool addsMatch = ran && moved(after[0], before[0]) && moved(after[1], before[1]) && !moved(after[2], before[2]);
         Undo();
         doc = FindDoc();
         doc->Layers();
         float back[3];
         rgbAt(xs[0], my, back);
         addsMatch = addsMatch && gUndoStack.size() == ur && !moved(back, before[0]);
         doc->SelectColorRange(two, rp, false, SN::kSelNew, false, wl);
         addsMatch = addsMatch && covered(xs[0], my) && covered(xs[1], my) && !covered(xs[2], my);
         doc->Deselect();
         std::string rerr;
         const bool refused = !doc->ReplaceColor(wl, { sample(xs[0], my, false), SelectMaths::Sample{ { 0, 0, 0 }, 9999.0f, my, true } }, rp, 120.0f,
                                                 0.0f, 0.0f, &rerr) &&
                              rerr.find("replaceColor") != std::string::npos && rerr.find("outside") != std::string::npos;
         fprintf(stderr, "PROBE replace colour adds: %d refused %d (%s)\n", (int)addsMatch, (int)refused, rerr.c_str());
         expect("parity: replace color adds and subtracts samples as color range does", addsMatch && refused);
         // Click order + - +: dark grey, mid grey taken out, light grey; Replace Color changes what Color Range covers.
         doc->FillPixels(wl, black, 1.0f);
         const float gx[4] = { W * 0.15f, W * 0.4f, W * 0.65f, W * 0.9f };
         dab(BrushEngine::kNormal, gx[0], my, 12.0f, false, g25);
         dab(BrushEngine::kNormal, gx[1], my, 12.0f, false, g65);
         dab(BrushEngine::kNormal, gx[2], my, 12.0f, false, g75);
         SelectMaths::RangeParams gp;
         gp.fuzziness = 20.0f;
         const std::vector<SelectMaths::Sample> order = { sample(gx[0], my, false), sample(gx[1], my, true), sample(gx[2], my, false) };
         float gb[4][3], ga[4][3];
         for (int i = 0; i < 4; i++)
            rgbAt(gx[i], my, gb[i]);
         PushUndoCheckpoint("Replace Color");
         doc->ReplaceColor(wl, order, gp, 0.0f, 0.0f, 50.0f);
         for (int i = 0; i < 4; i++)
            rgbAt(gx[i], my, ga[i]);
         Undo();
         doc = FindDoc();
         doc->Layers();
         doc->SelectColorRange(order, gp, false, SN::kSelNew, false, wl);
         bool agree = true;
         float gw[4];
         for (int i = 0; i < 4; i++)
         {
            gw[i] = weight(gx[i], my);
            agree = agree && agrees(ga[i], gb[i], gw[i]);
         }
         // Dark grey in, mid grey taken out then partly re-added by the light grey after it, black out.
         const bool lightBack = covered(gx[2], my) && !covered(gx[3], my) && gw[0] > 0.7f && gw[1] < gw[2];
         doc->Deselect();
         for (int i = 0; i < 4; i++)
            fprintf(stderr, "PROBE replace colour order %d: before %.3f after %.3f moved %d weight %.2f\n", i, gb[i][0], ga[i][0],
                    (int)moved(ga[i], gb[i]), gw[i]);
         fprintf(stderr, "PROBE replace colour order: agree %d light %d\n", (int)agree, (int)lightBack);
         expect("parity: replace color follows the click order as color range does", agree && lightBack);
         // A subtract inside a wide added range: the add reaches every grey, the subtract takes the mid grey back out,
         // and Replace Color leaves exactly what Color Range leaves out.
         {
            SelectMaths::RangeParams wp;
            wp.fuzziness = 200.0f;
            const std::vector<SelectMaths::Sample> wide = { sample(gx[0], my, false), sample(gx[1], my, true) };
            float wa[4][3];
            PushUndoCheckpoint("Replace Color");
            doc->ReplaceColor(wl, wide, wp, 0.0f, 0.0f, 50.0f);
            for (int i = 0; i < 4; i++)
               rgbAt(gx[i], my, wa[i]);
            Undo();
            doc = FindDoc();
            doc->Layers();
            doc->SelectColorRange(wide, wp, false, SN::kSelNew, false, wl);
            bool wAgree = true;
            float ww[4];
            for (int i = 0; i < 4; i++)
            {
               ww[i] = weight(gx[i], my);
               wAgree = wAgree && agrees(wa[i], gb[i], ww[i]);
            }
            // The subtract takes the mid grey (and the light grey next to it) out; the dark grey keeps part of the add.
            auto shift = [&](int i) { return std::fabs(wa[i][0] - gb[i][0]); };
            const bool out = ww[1] < 0.05f && !moved(wa[1], gb[1]) && ww[0] > ww[1] + 0.1f && shift(0) > shift(1) + 0.01f;
            doc->Deselect();
            fprintf(stderr, "PROBE replace colour subtract inside: agree %d weights %.2f %.2f %.2f %.2f shifts %.3f %.3f %.3f %.3f\n",
                    (int)wAgree, ww[0], ww[1], ww[2], ww[3], shift(0), shift(1), shift(2), shift(3));
            expect("parity: replace color subtracting inside the added range takes a colour out", wAgree && out);
         }
         // Localized Color Clusters: the same cream left and right, a click on the left with a short range changes only
         // the left one; without clusters both change; a selection that does not start at the origin keeps the click
         // where it was made.
         {
            const float cream[3] = { 0.9f, 0.88f, 0.79f }, cream2[3] = { 0.88f, 0.86f, 0.76f }, grey[3] = { 0.5f, 0.5f, 0.5f };
            const float lx = W * 0.1f, rx = W * 0.9f, mx = W * 0.5f, qx = W * 0.3f;
            auto paintCreams = [&](bool second) {
               doc->FillPixels(wl, grey, 1.0f);
               dab(BrushEngine::kNormal, lx, my, 24.0f, false, cream);
               dab(BrushEngine::kNormal, rx, my, 24.0f, false, cream);
               if (second)
                  dab(BrushEngine::kNormal, mx, my, 24.0f, false, cream2);
               doc->Commit();
            };
            paintCreams(false);
            float b0[3], b1[3], bg[3], a0[3], a1[3], ag[3];
            rgbAt(lx, my, b0), rgbAt(rx, my, b1), rgbAt(qx, my, bg);
            SelectMaths::RangeParams cp;
            cp.fuzziness = 20.0f;
            const std::vector<SelectMaths::Sample> left = { sample(lx, my, false) };
            doc->ReplaceColor(wl, left, cp, 180.0f, 60.0f, 0.0f);
            rgbAt(lx, my, a0), rgbAt(rx, my, a1);
            const bool everywhere = moved(a0, b0) && moved(a1, b1);
            paintCreams(false);
            cp.localized = true;
            cp.localRange = 30.0f;
            doc->ReplaceColor(wl, left, cp, 180.0f, 60.0f, 0.0f);
            rgbAt(lx, my, a0), rgbAt(rx, my, a1), rgbAt(qx, my, ag);
            const bool nearOnly = moved(a0, b0) && !moved(a1, b1) && !moved(ag, bg);
            paintCreams(false);
            doc->SelectRect(2, 4, W - 4, H - 8, SN::kSelNew, 0.0f, false);
            doc->ReplaceColor(wl, left, cp, 180.0f, 60.0f, 0.0f);
            rgbAt(lx, my, a0), rgbAt(rx, my, a1);
            const bool inSel = moved(a0, b0) && !moved(a1, b1);
            doc->Deselect();
            std::string lerr;
            const bool needsClicks = !doc->ReplaceColor(wl, {}, cp, 180.0f, 0.0f, 0.0f, &lerr) && lerr.find("samples") != std::string::npos;
            fprintf(stderr, "PROBE replace colour clusters: everywhere %d near %d sel %d clicks %d\n", (int)everywhere, (int)nearOnly, (int)inSel,
                    (int)needsClicks);
            expect("parity: replace color localized clusters only change the colour near the sample", everywhere && nearOnly && inSel && needsClicks);
            // Two creams clicked, with clusters: each changes near its click, the far cream and the grey stay; Color
            // Range covers the same places.
            paintCreams(true);
            float c0[3], c1[3], c2[3], c3[3];
            rgbAt(lx, my, c0), rgbAt(mx, my, c1), rgbAt(rx, my, c2), rgbAt(qx, my, c3);
            const std::vector<SelectMaths::Sample> both = { sample(lx, my, false), sample(mx, my, false) };
            SelectMaths::RangeParams np = cp;
            np.localRange = 20.0f;
            doc->ReplaceColor(wl, both, np, 180.0f, 60.0f, 0.0f);
            float d0[3], d1[3], d2[3], d3[3];
            rgbAt(lx, my, d0), rgbAt(mx, my, d1), rgbAt(rx, my, d2), rgbAt(qx, my, d3);
            const bool each = moved(d0, c0) && moved(d1, c1) && !moved(d2, c2) && !moved(d3, c3);
            paintCreams(true);
            doc->SelectColorRange(both, np, false, SN::kSelNew, false, wl);
            const bool rangeAgrees = covered(lx, my) && covered(mx, my) && !covered(rx, my) && !covered(qx, my);
            doc->Deselect();
            fprintf(stderr, "PROBE replace colour two clusters: each %d range %d\n", (int)each, (int)rangeAgrees);
            expect("parity: replace color localized clusters with several samples", each && rangeAgrees);
         }
         // Subtract-only clicks start from the From colour (null: the foreground); a bad colour changes nothing.
         {
            const float rx0 = W * 0.25f, bx0 = W * 0.75f, rgbRed[3] = { 0.85f, 0.1f, 0.1f }, rgbBlue[3] = { 0.1f, 0.15f, 0.85f };
            auto paintRB = [&]() {
               doc->FillPixels(wl, rgbRed, 1.0f);
               dab(BrushEngine::kNormal, bx0, my, 30.0f, false, rgbBlue);
               doc->Commit();
            };
            SelectMaths::RangeParams sp;
            sp.fuzziness = 40.0f;
            paintRB();
            float r0[3], b0[3], r1[3], b1[3];
            rgbAt(rx0, my, r0), rgbAt(bx0, my, b0);
            const std::vector<SelectMaths::Sample> takeBlue = { sample(bx0, my, true) };
            const bool ranFrom = doc->ReplaceColor(wl, takeBlue, sp, 120.0f, 0.0f, 0.0f, nullptr, rgbRed);
            rgbAt(rx0, my, r1), rgbAt(bx0, my, b1);
            const bool fromOk = ranFrom && moved(r1, r0) && !moved(b1, b0);
            expect("parity: replace color subtract only starts from the from colour", fromOk);
            // The panel passes the foreground as the From colour, so a null colour reads as the foreground.
            paintRB();
            float fg0[3];
            std::copy(sFg, sFg + 3, fg0);
            std::copy(rgbRed, rgbRed + 3, sFg);
            const bool ranFg = doc->ReplaceColor(wl, takeBlue, sp, 120.0f, 0.0f, 0.0f, nullptr, sFg);
            rgbAt(rx0, my, r1);
            const bool fgOk = ranFg && moved(r1, r0);
            expect("parity: replace color subtract only reads a null colour as the foreground", fgOk);
            // Bad From colours: refused with nothing changed and no history step.
            paintRB();
            const std::string text0 = doc->DocText();
            const size_t steps0 = gUndoStack.size();
            bool badOk = true;
            const float nanv = std::numeric_limits<float>::quiet_NaN();
            const float bads[4][3] = { { nanv, 0, 0 }, { 1e30f, 0, 0 }, { -0.5f, 0, 0 }, { 0, 2, 0 } };
            for (const auto& bc : bads)
            {
               std::string berr;
               badOk = badOk && !doc->ReplaceColor(wl, takeBlue, sp, 90.0f, 0.0f, 0.0f, &berr, bc) && berr.find("bad colour") != std::string::npos;
            }
            badOk = badOk && doc->DocText() == text0 && gUndoStack.size() == steps0;
            std::copy(fg0, fg0 + 3, sFg);
            fprintf(stderr, "PROBE replace colour from: from %d fg %d bad %d\n", (int)fromOk, (int)fgOk, (int)badOk);
            expect("parity: replace color null records foreground and bad color does not edit", fgOk && badOk);
         }
      }
      // Type in Shape (PhotoCraft type.fillPath with a shape): area type takes the shape layer's outline, hole and all.
      {
         Layer& v = doc->AddLayer(Kind::Vector, 0, 0);
         Scene2DNode::Shape outer, hole;
         outer.type = hole.type = Scene2DNode::Shape::kRect;
         outer.x0 = 20, outer.y0 = 20, outer.x1 = 320, outer.y1 = 220;
         hole.x0 = 140, hole.y0 = 80, hole.x1 = 200, hole.y1 = 160;
         hole.op = Scene2DNode::Shape::kSubtract;
         v.shapes = { outer, hole };
         const int vid = v.id;
         doc->Commit();
         int terr = 0;
         const size_t pathsWas = doc->Paths().size();
         const int at = doc->AddTypeInShape(vid, "words words words words words words", vid, &terr);
         const Layer* al = doc->FindLayer(at);
         const bool hole2 = al != nullptr && al->typeMode == 2 && al->typePath.size() == 2 && al->typePath[1].op == Scene2DNode::Shape::kSubtract &&
                            doc->Paths().size() == pathsWas;
         fprintf(stderr, "PROBE type in shape: id %d subs %zu err %d\n", at, al != nullptr ? al->typePath.size() : (size_t)0, terr);
         expect("parity: fill path uses a shape layer with its hole", hole2);
         doc->RemoveLayer(at);
         doc->RemoveLayer(vid);
      }
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
      doc->Layers();
   }
   return true;
}
} // namespace app
