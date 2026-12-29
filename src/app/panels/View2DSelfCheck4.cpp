// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app
{
using json = nlohmann::json;

bool View2DPanelSelfCheckPart4(Scene2DNode*& doc, int& fails)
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
   // Pattern Stamp (ledger-gaps Block B): the checker tile repeats from the surface origin, and a whole-number scale
   // repeats it exactly bigger.
   {
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("Pattern test");
      const int pl = doc->AddPaintLayer();
      sPatternPick = 0;   // Checker: 8 px squares
      UsePattern(doc);
      auto stamp = [&](float scale) {
         BrushEngine::Brush b;
         b.mode = BrushEngine::kPatternStamp;
         b.hardness = 1.0f;
         b.size = 4.0f * (float)std::max(doc->Doc().w, doc->Doc().h);
         b.patternScale = scale;
         const bool ok = doc->BeginPaint(pl, 0, b, doc->Doc().w * 0.5f, doc->Doc().h * 0.5f, 1.0f);
         if (ok)
            doc->EndPaint();
         return ok;
      };
      float c0[3] = {}, c1[3] = {}, c2[3] = {};
      const float y = 4.5f;
      const bool one = stamp(1.0f) && doc->Pick(4.5f, y, c0, 1, pl) && doc->Pick(12.5f, y, c1, 1, pl);
      expect("Pattern stamp: the tile repeats (neighbouring squares differ)", one && std::fabs(c0[0] - c1[0]) > 0.9f);
      const bool two = stamp(2.0f) && doc->Pick(4.5f, y, c0, 1, pl) && doc->Pick(12.5f, y, c1, 1, pl) && doc->Pick(20.5f, y, c2, 1, pl);
      expect("Pattern stamp: scale 2 doubles the squares", two && std::fabs(c0[0] - c1[0]) < 0.1f && std::fabs(c1[0] - c2[0]) > 0.9f);
      // Aligned keeps the document's phase wherever a stroke starts; not aligned starts the tile at the first dab.
      auto stampAt = [&](float x0, bool aligned) {
         BrushEngine::Brush b;
         b.mode = BrushEngine::kPatternStamp;
         b.hardness = 1.0f;
         b.size = 4.0f * (float)std::max(doc->Doc().w, doc->Doc().h);
         b.patternAligned = aligned;
         const bool ok = doc->BeginPaint(pl, 0, b, x0, 0.5f, 1.0f);
         if (ok)
            doc->EndPaint();
         return ok;
      };
      float a0[3] = {}, a1[3] = {};
      const bool al = stampAt(100.0f, true) && doc->Pick(4.5f, y, a0, 1, pl) && stampAt(205.0f, true) && doc->Pick(4.5f, y, a1, 1, pl);
      expect("Pattern stamp: aligned strokes keep the document phase", al && std::fabs(a0[0] - a1[0]) < 0.1f);
      float n0[3] = {}, n1[3] = {};
      const bool un = stampAt(0.0f, false) && doc->Pick(4.5f, y, n0, 1, pl) && stampAt(8.0f, false) && doc->Pick(4.5f, y, n1, 1, pl);
      expect("Pattern stamp: not aligned, each stroke starts the tile at its first dab", un && std::fabs(n0[0] - n1[0]) > 0.9f);
      // An explicit phase of one square flips the checker in both modes.
      auto stampPhase = [&](float x0, bool aligned, float phase) {
         BrushEngine::Brush b;
         b.mode = BrushEngine::kPatternStamp;
         b.hardness = 1.0f;
         b.size = 4.0f * (float)std::max(doc->Doc().w, doc->Doc().h);
         b.patternAligned = aligned;
         b.patternPhase[0] = phase;
         const bool ok = doc->BeginPaint(pl, 0, b, x0, 0.5f, 1.0f);
         if (ok)
            doc->EndPaint();
         return ok;
      };
      float p0[3] = {}, p1[3] = {}, q0[3] = {}, q1[3] = {};
      const bool ph = stampPhase(100.0f, true, 0.0f) && doc->Pick(4.5f, y, p0, 1, pl) && stampPhase(100.0f, true, 8.0f) &&
                      doc->Pick(4.5f, y, p1, 1, pl) && stampPhase(0.0f, false, 0.0f) && doc->Pick(4.5f, y, q0, 1, pl) &&
                      stampPhase(0.0f, false, 8.0f) && doc->Pick(4.5f, y, q1, 1, pl);
      expect("Pattern stamp: explicit phase overrides both alignment modes",
             ph && std::fabs(p0[0] - p1[0]) > 0.9f && std::fabs(q0[0] - q1[0]) > 0.9f);
      // A rectangular tile repeats at its own width and height.
      {
         const int tw = 16, th = 4;
         std::vector<uint8_t> tile((size_t)tw * th * 4, 255);
         for (int ty = 0; ty < th; ty++)
            for (int tx = 0; tx < tw; tx++)
            {
               uint8_t* t = &tile[((size_t)ty * tw + tx) * 4];
               t[0] = tx < tw / 2 ? 255 : 0;
               t[1] = ty < th / 2 ? 255 : 0;
               t[2] = 0;
            }
         float r0[3] = {}, r1[3] = {}, r2[3] = {}, g0[3] = {}, g1[3] = {};
         const bool rect = doc->SetPattern(tile, tw, th, 0x5EC7A9u) && stamp(1.0f) && doc->Pick(4.5f, 0.5f, r0, 1, pl) &&
                           doc->Pick(12.5f, 0.5f, r1, 1, pl) && doc->Pick(20.5f, 0.5f, r2, 1, pl) && doc->Pick(4.5f, 2.5f, g0, 1, pl) &&
                           doc->Pick(4.5f, 4.5f, g1, 1, pl);
         expect("Pattern stamp: a rectangular pattern uses each axis size",
                rect && std::fabs(r0[0] - r1[0]) > 0.9f && std::fabs(r0[0] - r2[0]) < 0.1f && std::fabs(r0[1] - g0[1]) > 0.9f &&
                    std::fabs(r0[1] - g1[1]) < 0.1f);
      }
      // One stroke, one undo step: undo leaves the layer as it was.
      {
         const int el = doc->AddPaintLayer();
         sPatternPick = 0;
         UsePattern(doc);
         PushUndoCheckpoint("Pattern stamp");
         BrushEngine::Brush b;
         b.mode = BrushEngine::kPatternStamp;
         b.hardness = 1.0f;
         b.size = 40.0f;
         const bool painted = doc->BeginPaint(el, 0, b, 20.0f, 20.0f, 1.0f);
         if (painted)
            doc->EndPaint();
         std::vector<uint8_t> px;
         int pw = 0, phh = 0;
         const bool had = painted && doc->ReadPaint(el, px, pw, phh) && px.size() >= (size_t)pw * phh * 4 &&
                          px[((size_t)(phh - 1 - 20) * pw + 20) * 4 + 3] > 0;
         Undo();
         doc = FindDoc();
         bool clear = doc != nullptr && doc->ReadPaint(el, px, pw, phh) && px.size() >= (size_t)pw * phh * 4;
         if (clear)
            for (size_t i = 3; i < px.size() && clear; i += 4)
               clear = px[i] == 0;
         expect("Pattern stamp: paints the tile and one undo takes it back", had && clear);
         if (doc == nullptr)
            return false;
      }
      // Per-dynamic curves and Fade (PhotoCraft brush_dynamics tests): size and opacity each answer pressure through
      // their own curve, a preset round trip keeps the curve and setting it back gives the linear response; Fade
      // ramps a dynamic to nothing over its step count.
      {
         const float dx = doc->Doc().w * 0.5f, dy = doc->Doc().h * 0.5f;
         auto dabAt = [&](const BrushEngine::Brush& b, float p, int& width, float& alpha) {
            const int l = doc->AddPaintLayer();
            const bool ok = doc->BeginPaint(l, 0, b, dx, dy, p);
            if (ok)
               doc->EndPaint();
            std::vector<uint8_t> px;
            int pw = 0, ph = 0;
            width = 0;
            alpha = 0.0f;
            if (ok && doc->ReadPaint(l, px, pw, ph) && px.size() >= (size_t)pw * ph * 4)
            {
               const int rr = ph - 1 - (int)dy;
               for (int x = 0; x < pw; x++)
                  width += px[((size_t)rr * pw + x) * 4 + 3] > 0 ? 1 : 0;
               alpha = px[((size_t)rr * pw + (int)dx) * 4 + 3] / 255.0f;
            }
            doc->RemoveLayer(l);
            return ok;
         };
         BrushEngine::Brush cb;
         cb.mode = BrushEngine::kNormal;
         cb.hardness = 1.0f;
         cb.size = 40.0f;
         cb.pressureSize = true;
         cb.pressureOpacity = true;
         cb.sizeCurveMid = 0.2f;
         // A fixed seed: a soft edge is dithered by a seeded +-1/255, which shows or hides the outermost pixel, so two
         // strokes with fresh seeds can differ by a pixel in width (Linux CI: 24 against 23).
         cb.seed = 0x5eedu;
         int wCurve = 0, wLin = 0, wBack = 0;
         float aCurve = 0.0f, aLin = 0.0f, aBack = 0.0f;
         const bool c1 = dabAt(cb, 0.5f, wCurve, aCurve);
         BrushEngine::Brush lin = cb;
         lin.sizeCurveMid = 0.5f;
         const bool c2 = dabAt(lin, 0.5f, wLin, aLin);
         fprintf(stderr, "PROBE curves: curve width %d alpha %.2f linear width %d alpha %.2f\n", wCurve, aCurve, wLin, aLin);
         // The width that shows (alpha over half a level) of a hard round dab of this diameter at opacity 0.5: the
         // measured tip (BrushEngine RoundTip) has a soft shoulder of about a pixel past its radius.
         auto shows = [&](float dia) {
            int n = 0;
            for (int x = 0; x < (int)doc->Doc().w; x++)
               n += BrushEngine::RoundTipWeight(std::fabs((float)x + 0.5f - dx), dia * 0.5f, 1.0f) * 0.5f * 255.0f >= 0.5f ? 1 : 0;
            return n;
         };
         expect("parity: each dynamic responds through its own curve",
                c1 && c2 && std::abs(wCurve - shows(8.0f)) <= 2 && std::abs(wLin - shows(20.0f)) <= 2 && std::fabs(aCurve - 0.5f) < 0.06f &&
                    std::fabs(aLin - 0.5f) < 0.06f);
         // Round trip through the preset fields, then set the curve back to linear.
         std::map<std::string, std::vector<float>> kept;
         BrushFields(cb, [&](const char* n, float* v, int c) { kept[n] = std::vector<float>(v, v + c); });
         BrushEngine::Brush rt;
         BrushFields(rt, [&](const char* n, float* v, int c) {
            auto it = kept.find(n);
            if (it != kept.end())
               for (int k = 0; k < c && k < (int)it->second.size(); k++)
                  v[k] = it->second[k];
         });
         const bool kept1 = std::fabs(rt.sizeCurveMid - 0.2f) < 1e-4f && std::fabs(rt.opacityCurveMid - 0.5f) < 1e-4f;
         rt.sizeCurveMid = 0.5f;
         rt.seed = cb.seed;   // the replay seed is not a preset field
         const bool c3 = dabAt(rt, 0.5f, wBack, aBack);
         fprintf(stderr, "PROBE curve preset: kept %d back width %d\n", kept1, wBack);
         expect("parity: set brush takes a per dynamic curve and a patch resets it", kept1 && c3 && wBack == wLin);
         // Fade: opacity ramps to nothing over ten dabs, so the far end of a long drag stays clear.
         BrushEngine::Brush fb;
         fb.mode = BrushEngine::kNormal;
         fb.hardness = 1.0f;
         fb.size = 10.0f;
         fb.spacing = 0.5f;
         fb.fadeOpacity = 10;
         const int fl = doc->AddPaintLayer();
         const float x0 = dx - 100.0f;
         bool fok = doc->BeginPaint(fl, 0, fb, x0, dy, 1.0f);
         if (fok)
         {
            for (int k = 1; k <= 40; k++)
               doc->PaintTo(x0 + 5.0f * k, dy, 1.0f);
            doc->EndPaint();
         }
         std::vector<uint8_t> fp;
         int fw = 0, fh = 0;
         float aStart = 0.0f, aMid = 0.0f, aFar = 1.0f;
         if (fok && doc->ReadPaint(fl, fp, fw, fh) && fp.size() >= (size_t)fw * fh * 4)
         {
            const int rr = fh - 1 - (int)dy;
            auto at = [&](float x) { return fp[((size_t)rr * fw + (int)x) * 4 + 3] / 255.0f; };
            aStart = at(x0);
            aMid = at(x0 + 25.0f);
            aFar = at(x0 + 150.0f);
         }
         else
            fok = false;
         fprintf(stderr, "PROBE fade: start %.2f mid %.2f far %.2f\n", aStart, aMid, aFar);
         expect("parity: fade ramps over steps", fok && aStart > 0.5f && aMid > 0.0f && aMid < aStart && aFar == 0.0f);
         doc->RemoveLayer(fl);
      }
      // Pattern stamp parity (PhotoCraft pattern_stamp tests): blend modes, Behind, Impressionist, measured origins, the
      // live stroke against its commit, the mask target and the tile seam.
      {
         const float big = 4.0f * (float)std::max(doc->Doc().w, doc->Doc().h);
         const float cx = doc->Doc().w * 0.5f, cy = doc->Doc().h * 0.5f;
         auto solidTile = [&](float r, float g, float bl) {
            std::vector<uint8_t> t((size_t)16 * 16 * 4, 255);
            for (size_t i = 0; i < t.size(); i += 4)
            {
               t[i] = (uint8_t)std::lround(r * 255.0f);
               t[i + 1] = (uint8_t)std::lround(g * 255.0f);
               t[i + 2] = (uint8_t)std::lround(bl * 255.0f);
            }
            return doc->SetPattern(t, 16, 16, 0);
         };
         auto greyDab = [&](int id, float x, float yy, float size, float g) {
            BrushEngine::Brush b;
            b.mode = BrushEngine::kNormal;
            b.hardness = 1.0f;
            b.size = size;
            b.color[0] = b.color[1] = b.color[2] = g;
            const bool ok = doc->BeginPaint(id, 0, b, x, yy, 1.0f);
            if (ok)
               doc->EndPaint();
            return ok;
         };
         auto patBrush = [&](int blend) {
            BrushEngine::Brush b;
            b.mode = BrushEngine::kPatternStamp;
            b.hardness = 1.0f;
            b.size = big;
            b.sourceBlend = blend;
            return b;
         };
         auto stampWith = [&](int id, const BrushEngine::Brush& b, float x, float yy) {
            const bool ok = doc->BeginPaint(id, 0, b, x, yy, 1.0f);
            if (ok)
               doc->EndPaint();
            return ok;
         };
         auto near3 = [](const float* c, float r, float g, float bl) {
            return std::fabs(c[0] - r) < 0.04f && std::fabs(c[1] - g) < 0.04f && std::fabs(c[2] - bl) < 0.04f;
         };
         // Other modes still paint over the pixels: red over mid grey multiplies, screens or replaces.
         {
            const int bl = doc->AddPaintLayer();
            float m[3] = {}, s[3] = {}, n[3] = {};
            const bool ok = solidTile(1.0f, 0.0f, 0.0f) && greyDab(bl, cx, cy, big, 0.5f) && stampWith(bl, patBrush(1), cx, cy) &&
                            doc->Pick(cx, cy, m, 1, bl) && greyDab(bl, cx, cy, big, 0.5f) && stampWith(bl, patBrush(2), cx, cy) &&
                            doc->Pick(cx, cy, s, 1, bl) && greyDab(bl, cx, cy, big, 0.5f) && stampWith(bl, patBrush(0), cx, cy) &&
                            doc->Pick(cx, cy, n, 1, bl);
            fprintf(stderr, "PROBE pattern blend: multiply %.2f %.2f %.2f screen %.2f %.2f %.2f normal %.2f %.2f %.2f\n", m[0], m[1], m[2], s[0], s[1],
                    s[2], n[0], n[1], n[2]);
            expect("parity: other modes still paint over the pixels",
                   ok && near3(m, 0.5f, 0.0f, 0.0f) && near3(s, 1.0f, 0.5f, 0.5f) && near3(n, 1.0f, 0.0f, 0.0f));
            doc->RemoveLayer(bl);
         }
         // The live picture while a stroke is down equals the picture once it is committed.
         auto livePicture = [&]() {
            static int frame = 7400000;
            doc->CookIfNeeded(++frame);
            std::vector<uint8_t> px;
            int w = 0, h = 0;
            doc->ReadOutput(px, w, h);
            return px;
         };
         auto liveVsCommit = [&](int id, const BrushEngine::Brush& b, float x, float yy, int& diff, bool& changed) {
            const std::vector<uint8_t> before = livePicture();
            if (!doc->BeginPaint(id, 0, b, x, yy, 1.0f))
               return false;
            doc->PaintTo(x + 4.0f, yy, 1.0f);
            const std::vector<uint8_t> live = livePicture();
            doc->EndPaint();
            const std::vector<uint8_t> done = livePicture();
            diff = 0;
            changed = live != before;
            if (live.size() != done.size() || live.empty())
               return false;
            for (size_t i = 0; i < live.size(); i++)
               diff = std::max(diff, std::abs((int)live[i] - (int)done[i]));
            return true;
         };
         {
            const int ll = doc->AddPaintLayer();
            sPatternPick = 0;
            UsePattern(doc);
            int diff = 255;
            bool changed = false;
            BrushEngine::Brush b = patBrush(0);
            b.size = 60.0f;
            const bool ok = liveVsCommit(ll, b, cx, cy, diff, changed);
            fprintf(stderr, "PROBE pattern live: ok %d changed %d diff %d\n", ok, changed, diff);
            expect("parity: live pattern stamp matches the commit", ok && changed && diff <= 2);
            doc->RemoveLayer(ll);
         }
         // Behind paints only where the layer is clear, live and committed alike.
         {
            const int bh = doc->AddPaintLayer();
            float under[3] = {}, open[3] = {};
            const bool ok = solidTile(1.0f, 0.0f, 0.0f) && greyDab(bh, cx, cy, 20.0f, 0.5f) && stampWith(bh, patBrush(7), cx, cy) &&
                            doc->Pick(cx, cy, under, 1, bh) && doc->Pick(cx + 60.0f, cy, open, 1, bh);
            expect("parity: pattern stamp behind keeps painted pixels and fills the clear ones", ok && near3(under, 0.5f, 0.5f, 0.5f) && near3(open, 1.0f, 0.0f, 0.0f));
            const int bh2 = doc->AddPaintLayer();
            int diff = 255;
            bool changed = false;
            const bool ok2 = greyDab(bh2, cx, cy, 20.0f, 0.5f) && liveVsCommit(bh2, patBrush(7), cx, cy, diff, changed);
            fprintf(stderr, "PROBE pattern behind live: ok %d changed %d diff %d\n", ok2, changed, diff);
            expect("parity: the live behind stroke matches the commit", ok2 && changed && diff <= 2);
            doc->RemoveLayer(bh2);
            doc->RemoveLayer(bh);
         }
         // Impressionist: seeded, so the same seed replays the same stroke and another seed scatters differently; with
         // Behind picked it still paints as in Normal (over painted pixels).
         {
            sPatternPick = 0;
            UsePattern(doc);
            auto impStroke = [&](int id, uint32_t seed, int blend, std::vector<uint8_t>& px) {
               BrushEngine::Brush b = patBrush(blend);
               b.impressionist = true;
               b.seed = seed;
               b.size = 6.0f;
               if (!doc->BeginPaint(id, 0, b, 10.0f, 10.0f, 1.0f))
                  return false;
               doc->PaintTo(100.0f, 10.0f, 1.0f);
               doc->PaintTo(100.0f, 60.0f, 1.0f);
               doc->EndPaint();
               int w = 0, h = 0;
               return doc->ReadPaint(id, px, w, h) && !px.empty();
            };
            const int i1 = doc->AddPaintLayer(), i2 = doc->AddPaintLayer(), i3 = doc->AddPaintLayer();
            std::vector<uint8_t> a, b2, c;
            const bool ok = impStroke(i1, 1234u, 0, a) && impStroke(i2, 1234u, 0, b2) && impStroke(i3, 99u, 0, c);
            fprintf(stderr, "PROBE pattern impressionist: ok %d same %d other differs %d\n", ok, a == b2, a != c);
            expect("parity: pattern stamp impressionist is seeded and replayable", ok && a == b2 && a != c);
            const int i4 = doc->AddPaintLayer();
            std::vector<uint8_t> d;
            float g[3] = {};
            const bool ok4 = greyDab(i4, cx, cy, big, 0.5f) && impStroke(i4, 1234u, 7, d) && doc->Pick(55.0f, 10.0f, g, 1, i4);
            // The same seeded stroke in Normal over the same grey: Behind must give the same pixels, and must paint.
            const int i5 = doc->AddPaintLayer();
            std::vector<uint8_t> e;
            const bool ok5 = greyDab(i5, cx, cy, big, 0.5f) && impStroke(i5, 1234u, 0, e);
            expect("parity: impressionist paints as in normal when behind is picked",
                   ok4 && ok5 && d == e && std::fabs(g[0] - 0.5f) > 0.05f);
            doc->RemoveLayer(i5);
            doc->RemoveLayer(i4);
            doc->RemoveLayer(i3);
            doc->RemoveLayer(i2);
            doc->RemoveLayer(i1);
         }
         // Measured origins (PhotoCraft's stamp_phase): not aligned, each axis starts from half its tile plus one pixel,
         // mirrored about the first point, whatever the tip size. Left half red, right half blue.
         {
            const int ml = doc->AddPaintLayer();
            struct Case { int edge; float first; float origin; };
            const Case cases[] = { { 20, 5.0f, 6.0f }, { 20, 50.0f, 1.0f }, { 20, 61.0f, 10.0f }, { 20, 45.0f, 6.0f }, { 30, 150.0f, 16.0f } };
            bool all = doc->Doc().w > 200;
            for (const Case& k : cases)
            {
               std::vector<uint8_t> t((size_t)k.edge * k.edge * 4, 255);
               for (int ty = 0; ty < k.edge; ty++)
                  for (int tx = 0; tx < k.edge; tx++)
                  {
                     uint8_t* q = &t[((size_t)ty * k.edge + tx) * 4];
                     q[0] = tx < k.edge / 2 ? 255 : 0;
                     q[1] = 0;
                     q[2] = tx < k.edge / 2 ? 0 : 255;
                  }
               for (float tip : { big, 0.75f * big })
               {
                  BrushEngine::Brush b = patBrush(0);
                  b.patternAligned = false;
                  b.size = tip;
                  float r0[3] = {}, b0[3] = {}, wrapc[3] = {};
                  const bool ok = doc->SetPattern(t, k.edge, k.edge, 0) && stampWith(ml, b, k.first, 4.5f) && doc->Pick(k.origin + 1.5f, 4.5f, r0, 1, ml) &&
                                  doc->Pick(k.origin + k.edge / 2 + 1.5f, 4.5f, b0, 1, ml) && doc->Pick(k.origin - 0.5f, 4.5f, wrapc, 1, ml);
                  const bool hit = ok && near3(r0, 1.0f, 0.0f, 0.0f) && near3(b0, 0.0f, 0.0f, 1.0f) && near3(wrapc, 0.0f, 0.0f, 1.0f);
                  if (!hit)
                     fprintf(stderr, "PROBE pattern origin miss: edge %d first %.0f origin %.0f tip %.0f r %.2f b %.2f\n", k.edge, k.first, k.origin, tip, r0[0],
                             b0[2]);
                  all = all && hit;
               }
            }
            expect("parity: measured origins paint reference pixels independent of tip size", all);
            doc->RemoveLayer(ml);
         }
         // The tile seam: a row across several repeats equals a direct lookup of the tile, with no seam column.
         {
            const int sl = doc->AddPaintLayer();
            sPatternPick = 0;
            UsePattern(doc);
            std::vector<uint8_t> tile;
            int tw = 0, th = 0;
            bool ok = Scene2DNode::BuiltinPattern(0, tile, tw, th) && tw > 0 && stampWith(sl, patBrush(0), cx, cy);
            float first[3] = {};
            ok = ok && doc->Pick(0.5f, 4.5f, first, 1, sl);
            int bad = 0;
            for (int x = 0; ok && x < 3 * tw; x++)
            {
               float c[3] = {};
               if (!doc->Pick(x + 0.5f, 4.5f, c, 1, sl))
               {
                  ok = false;
                  break;
               }
               // Within one tile row the checker flips every half tile; the first pixel fixes which row it is.
               const bool flip = (x % tw) >= tw / 2;
               const float want = flip ? 1.0f - first[0] : first[0];
               bad += std::fabs(c[0] - want) > 0.1f ? 1 : 0;
            }
            fprintf(stderr, "PROBE pattern seam: tile %d bad %d\n", tw, bad);
            expect("parity: pattern stamp tile seam matches an untilled reference", ok && bad == 0);
            doc->RemoveLayer(sl);
         }
         // The mask target: the tile paints the layer's mask, the layer's pixels stay as they were.
         {
            const int kl = doc->AddPaintLayer();
            sPatternPick = 0;
            UsePattern(doc);
            std::vector<uint8_t> before, after;
            int w = 0, h = 0;
            bool ok = greyDab(kl, cx, cy, big, 0.5f) && doc->AddPixelMask(kl) && doc->ReadPaint(kl, before, w, h);
            const Layer* kL = doc->FindLayer(kl);
            const std::vector<std::string> m0 = kL != nullptr ? kL->mtiles : std::vector<std::string>();
            BrushEngine::Brush b = patBrush(0);
            b.size = 60.0f;
            ok = ok && doc->BeginPaint(kl, 1, b, cx, cy, 1.0f);
            if (ok)
               doc->EndPaint();
            ok = ok && doc->ReadPaint(kl, after, w, h);
            kL = doc->FindLayer(kl);
            const bool maskMoved = kL != nullptr && kL->mtiles != m0;
            fprintf(stderr, "PROBE pattern mask: ok %d mask changed %d pixels same %d\n", ok, maskMoved, before == after);
            expect("parity: live pattern stamp paints the targeted mask", ok && maskMoved && before == after);
            doc->RemoveLayer(kl);
         }
         // Protect Texture: picking another preset keeps the grain pattern, its mode comes from the new preset.
         {
            BrushEngine::Brush cur, next;
            cur.grain = 1;
            cur.grainTex = 77;
            cur.grainTexW = cur.grainTexH = 32;
            cur.grainMode = 0;
            cur.protectTexture = true;
            next.grain = 2;
            next.grainMode = 2;
            const BrushEngine::Brush kept = BrushEngine::WithProtectedTexture(next, cur);
            BrushEngine::Brush off = cur;
            off.protectTexture = false;
            const BrushEngine::Brush plain = BrushEngine::WithProtectedTexture(next, off);
            expect("parity: protect texture keeps pattern",
                   kept.grain == 1 && kept.grainTex == 77u && kept.grainTexW == 32 && kept.grainMode == 2 && plain.grain == 2 && plain.grainTex == 0u);
         }
         // Sharpen Protect Detail (PhotoCraft retouch_sharpen_protect_detail_tests): a 96 | 160 step and a lone
         // 160 pixel, one click of a hard 40 px tip at a strength, read back in 8-bit levels.
         {
            const int sp = doc->AddPaintLayer();
            const int ex = (int)cx, ey = (int)cy;
            auto lv = [&](int x, int y) {
               float c[3] = {};
               doc->Pick((float)x + 0.5f, (float)y + 0.5f, c, 1, sp);
               return (int)std::lround(std::clamp(c[0], 0.0f, 1.0f) * 255.0f);
            };
            auto stepImage = [&]() {
               const float lo[3] = { 96 / 255.0f, 96 / 255.0f, 96 / 255.0f }, hi[3] = { 160 / 255.0f, 160 / 255.0f, 160 / 255.0f };
               doc->Deselect();
               bool ok = doc->FillPixels(sp, hi, 1.0f);
               doc->SelectRect(0.0f, 0.0f, (float)ex, (float)doc->Doc().h, 0, 0.0f, false);
               ok = ok && doc->FillPixels(sp, lo, 1.0f);
               doc->Deselect();
               return ok;
            };
            auto sharpen = [&](int mode, float strength, float x0, float x1, int dabs) {
               BrushEngine::Brush b;
               b.mode = BrushEngine::kSharpen;
               b.size = 40.0f;
               b.hardness = 1.0f;
               b.opacity = strength;
               b.sharpMode = mode;
               bool ok = doc->BeginPaint(sp, 0, b, x0, (float)ey + 0.5f, 1.0f);
               if (ok)
               {
                  for (int k = 1; k < dabs; k++)
                     doc->PaintTo(x0 + (x1 - x0) * k / (dabs - 1), (float)ey + 0.5f, 1.0f);
                  doc->EndPaint();
               }
               return ok;
            };
            auto at = [&](int xd) { return lv(ex + xd - 400, ey); };
            bool ok = stepImage() && sharpen(3, 1.0f, (float)ex + 0.5f, 0, 1);
            const int want[7][2] = { { 396, 94 }, { 397, 92 }, { 398, 91 }, { 399, 90 }, { 400, 164 }, { 401, 163 }, { 402, 161 } };
            bool full = ok;
            for (const auto& w : want)
               full = full && std::abs(at(w[0]) - w[1]) <= 3;
            fprintf(stderr, "PROBE protect step 100: %d %d %d %d | %d %d %d\n", at(396), at(397), at(398), at(399), at(400), at(401), at(402));
            ok = ok && stepImage() && sharpen(3, 0.5f, (float)ex + 0.5f, 0, 1);
            const int h399 = at(399), h400 = at(400);
            ok = ok && stepImage() && sharpen(3, 0.25f, (float)ex + 0.5f, 0, 1);
            const int q399 = at(399), q400 = at(400);
            ok = ok && stepImage() && sharpen(3, 0.01f, (float)ex + 0.5f, 0, 1);
            bool same = ok;
            for (int x = ex - 20; x < ex + 20 && same; x++)
               same = lv(x, ey) == (x < ex ? 96 : 160);
            fprintf(stderr, "PROBE protect step: half %d/%d quarter %d/%d one%% same %d\n", h399, h400, q399, q400, same);
            expect("parity: one click on the step gives a low halo that follows strength",
                   full && std::abs(h399 - 93) <= 2 && std::abs(h400 - 162) <= 2 && q399 < 96 && q400 > 160 && same);
            // A lone pixel: Protect Detail lifts it a little, the plain unsharp mask a lot.
            auto lone = [&](int mode) {
               const float lo[3] = { 96 / 255.0f, 96 / 255.0f, 96 / 255.0f }, hi[3] = { 160 / 255.0f, 160 / 255.0f, 160 / 255.0f };
               doc->Deselect();
               bool k = doc->FillPixels(sp, lo, 1.0f);
               doc->SelectRect((float)ex, (float)ey, (float)ex + 1.0f, (float)ey + 1.0f, 0, 0.0f, false);
               k = k && doc->FillPixels(sp, hi, 1.0f);
               doc->Deselect();
               return k && sharpen(mode, 1.0f, (float)ex + 0.5f, 0, 1);
            };
            bool lok = lone(3);
            const int centre = lv(ex, ey);
            bool ring = lok;
            for (int dy = -1; dy <= 1; dy++)
               for (int dx = -1; dx <= 1; dx++)
                  if (dx != 0 || dy != 0)
                     ring = ring && lv(ex + dx, ey + dy) >= 93 && lv(ex + dx, ey + dy) <= 95;
            lok = lok && lone(1);
            const int offC = lv(ex, ey);
            fprintf(stderr, "PROBE protect lone: centre %d ring %d off %d\n", centre, ring, offC);
            expect("parity: one click on a lone pixel lifts it gently",
                   lok && ring && std::abs(centre - 168) <= 4 && centre > 160 && 2 * (centre - 160) < offC - 160);
            // Three drags across the step, each a stroke of its own: the halo widens, the sides stay monotone.
            bool dok = stepImage();
            int halos[3] = {};
            bool mono = dok, noRing = dok;
            for (int d = 0; d < 3 && dok; d++)
            {
               dok = sharpen(3, 1.0f, (float)ex - 30.0f, (float)ex + 30.0f, 7);
               int halo = 0;
               for (int x = ex - 40; x < ex + 40; x++)
               {
                  const int v = lv(x, ey);
                  halo += std::abs(v - (x < ex ? 96 : 160)) >= 2 ? 1 : 0;
                  noRing = noRing && (x < ex ? v < 255 : v > 0);
               }
               halos[d] = halo;
               for (int x = ex - 5; x < ex - 1; x++)
                  mono = mono && lv(x, ey) >= lv(x + 1, ey);
               for (int x = ex; x < ex + 4; x++)
                  mono = mono && lv(x, ey) >= lv(x + 1, ey);
            }
            fprintf(stderr, "PROBE protect drags: halos %d %d %d mono %d noring %d\n", halos[0], halos[1], halos[2], mono, noRing);
            expect("parity: three drags widen the halo without ringing between black and white", dok && mono && noRing && halos[0] < halos[2]);
            doc->RemoveLayer(sp);
         }
         // Mixer load (PhotoCraft mixer.rs and brush_cmds tests): a new colour loads the brush, the automatic Clean and
         // Load run after the stroke, and with Load off a new foreground still loads at the next stroke.
         {
            const float blue[3] = { 0.0f, 0.0f, 1.0f }, green[3] = { 0.0f, 1.0f, 0.0f };
            BrushEngine::MixerState st;
            float nl[3] = {};
            bool m = st.NextLoad(blue, nl) && MixerState3(nl, blue);
            st.BeginStroke(blue);
            m = m && st.hasRes && MixerState3(st.res, blue) && st.amount == 1.0f;
            st.EndStroke(blue, true, false);
            m = m && !st.NextLoad(blue, nl);
            st.BeginStroke(blue);
            m = m && !st.hasRes && !st.hasPick;
            m = m && st.NextLoad(green, nl) && MixerState3(nl, green);
            st.BeginStroke(green);
            m = m && st.hasRes && MixerState3(st.res, green) && st.amount == 1.0f;
            st.amount = 0.1f;
            st.hasPick = true;
            st.EndStroke(green, false, true);
            m = m && st.hasRes && MixerState3(st.res, green) && st.amount == 1.0f && st.hasPick;
            st.EndStroke(green, true, true);
            m = m && st.hasRes && MixerState3(st.res, green) && st.amount == 1.0f && !st.hasPick;
            expect("parity: a new color loads the brush and the automatic options run after the stroke", m);
            // On the canvas: a red layer, a wet brush with Clean on and Load off.
            const int mx = doc->AddPaintLayer();
            const float red[4] = { 1.0f, 0.0f, 0.0f };
            doc->Deselect();
            bool ok = doc->FillPixels(mx, red, 1.0f);
            auto row = [&](const float* col, float yy, float out[3]) {
               BrushEngine::Brush b;
               b.mode = BrushEngine::kNormal;
               b.size = 6.0f;
               b.hardness = 1.0f;
               b.spacing = 0.25f;
               b.wet = 0.5f;
               b.refill = 0.5f;
               b.autoClean = true;
               b.autoLoad = false;
               std::copy(col, col + 3, b.color);
               bool k = doc->BeginPaint(mx, 0, b, cx - 95.0f, yy, 1.0f);
               if (k)
               {
                  for (int i = 1; i <= 19; i++)
                     doc->PaintTo(cx - 95.0f + 10.0f * i, yy, 1.0f);
                  doc->EndPaint();
               }
               return k && doc->Pick(cx, yy, out, 1, mx);
            };
            float c1[3] = {}, c2[3] = {}, c3[3] = {};
            ok = ok && row(blue, cy - 10.0f, c1) && row(green, cy, c2) && row(green, cy + 10.0f, c3);
            fprintf(stderr, "PROBE mixer load: %.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f\n", c1[0], c1[1], c1[2], c2[0], c2[1], c2[2], c3[0],
                    c3[1], c3[2]);
            expect("parity: with the automatic load off a new foreground loads at the next stroke",
                   ok && c1[2] > 0.2f && c2[1] > 0.2f && c3[1] < 0.01f && c3[2] < 0.01f && c3[0] > 0.1f);
            doc->RemoveLayer(mx);
         }
         // Smudge modes (PhotoCraft smudge_mode_tests): a drag from the left colour across the boundary into the right.
         {
            const float RED[3] = { 200 / 255.0f, 40 / 255.0f, 40 / 255.0f }, BLUE[3] = { 40 / 255.0f, 40 / 255.0f, 200 / 255.0f };
            const float BLACK[3] = { 0, 0, 0 }, WHITE[3] = { 1, 1, 1 };
            const int sm = doc->AddPaintLayer();
            auto lumOf = [](const float* c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; };
            auto dragged = [&](const float* l, const float* r, int mode) {
               doc->Deselect();
               bool ok = doc->FillPixels(sm, r, 1.0f);
               doc->SelectRect(0.0f, 0.0f, cx, (float)doc->Doc().h, 0, 0.0f, false);
               ok = ok && doc->FillPixels(sm, l, 1.0f);
               doc->Deselect();
               BrushEngine::Brush b;
               b.mode = BrushEngine::kSmudge;
               b.size = 30.0f;
               b.hardness = 0.5f;
               b.opacity = b.flow = 1.0f;
               b.smudgeMode = mode;
               ok = ok && doc->BeginPaint(sm, 0, b, cx - 40.0f, cy, 1.0f);
               if (ok)
               {
                  for (int k = 1; k <= 8; k++)
                     doc->PaintTo(cx - 40.0f + 10.0f * k, cy, 1.0f);
                  doc->EndPaint();
               }
               return ok;
            };
            const float xs[3] = { cx + 2.5f, cx + 10.5f, cx + 20.5f };
            struct Row { float c[3][3]; };
            auto sample = [&](const float* l, const float* r, int mode, Row& out) {
               bool ok = dragged(l, r, mode);
               for (int i = 0; i < 3 && ok; i++)
                  ok = doc->Pick(xs[i], cy, out.c[i], 1, sm);
               return ok;
            };
            Row n {}, dk {}, lt {};
            bool ok = sample(RED, BLUE, 0, n) && sample(RED, BLUE, 1, dk) && sample(RED, BLUE, 2, lt);
            bool minmax = ok, differs = false;
            for (int i = 0; i < 3; i++)
               for (int c = 0; c < 3; c++)
               {
                  minmax = minmax && dk.c[i][c] <= BLUE[c] + 0.02f && lt.c[i][c] >= BLUE[c] - 0.02f;
                  differs = differs || std::fabs(dk.c[i][c] - n.c[i][c]) > 0.05f;
               }
            fprintf(stderr, "PROBE smudge darken/lighten: ok %d minmax %d differs %d dk %.2f %.2f %.2f lt %.2f %.2f %.2f\n", ok, minmax, differs, dk.c[0][0],
                    dk.c[0][1], dk.c[0][2], lt.c[0][0], lt.c[0][1], lt.c[0][2]);
            expect("parity: darken keeps the minimum and lighten the maximum", minmax && differs);
            // Hue, Saturation and Color keep the blue's luminosity; Luminosity keeps a blue with equal red and green.
            bool comp = ok;
            Row hu {}, sa {}, co {}, lu {};
            comp = comp && sample(RED, BLUE, 3, hu) && sample(RED, BLUE, 4, sa) && sample(RED, BLUE, 5, co) && sample(RED, BLUE, 6, lu);
            for (int i = 0; i < 3 && comp; i++)
            {
               comp = std::fabs(lumOf(hu.c[i]) - lumOf(BLUE)) < 0.02f && std::fabs(lumOf(sa.c[i]) - lumOf(BLUE)) < 0.02f &&
                      std::fabs(lumOf(co.c[i]) - lumOf(BLUE)) < 0.02f;
               comp = comp && std::fabs(lu.c[i][0] - lu.c[i][1]) < 0.02f && lu.c[i][2] > lu.c[i][0];
            }
            expect("parity: component modes take one component from the smudged colour", comp);
            // At the boundary: Hue and Color turn red at the blue's lightness, Saturation stays a blue, Luminosity a lighter
            // blue (the reference's [170,10,10], [49,49,130], [70,70,230]); the trail's end and off the stroke stay blue.
            float endC[3] = {}, offC[3] = {};
            const bool ends = doc->Pick(cx + 75.5f, cy, endC, 1, sm) && doc->Pick(cx + 10.5f, cy - 40.0f, offC, 1, sm);
            const float* h0 = hu.c[0];
            const float* c0 = co.c[0];
            const float* s0 = sa.c[0];
            const float* l0 = lu.c[0];
            const bool boundary = comp && ends && h0[0] > h0[2] + 0.2f && c0[0] > c0[2] + 0.2f && s0[2] > s0[0] + 0.1f && std::fabs(s0[0] - s0[1]) < 0.02f &&
                                  l0[2] > l0[0] && lumOf(l0) > lumOf(BLUE) + 0.03f && std::fabs(endC[2] - BLUE[2]) < 0.02f && std::fabs(offC[2] - BLUE[2]) < 0.01f &&
                                  std::fabs(offC[0] - BLUE[0]) < 0.01f;
            fprintf(stderr, "PROBE smudge boundary: hue %.2f %.2f %.2f sat %.2f %.2f %.2f color %.2f %.2f %.2f lum %.2f %.2f %.2f\n", h0[0], h0[1], h0[2], s0[0],
                    s0[1], s0[2], c0[0], c0[1], c0[2], l0[0], l0[1], l0[2]);
            expect("parity: component modes match the reference at the boundary", boundary);
            // Black into white: Lighten, Hue, Saturation and Color leave it; Darken and Luminosity give Normal's greys.
            Row bn {}, tmp {};
            bool bw = sample(BLACK, WHITE, 0, bn);
            const bool normalMoved = bw && bn.c[0][0] < 0.9f;
            for (int mode : { 2, 3, 4, 5 })
            {
               bw = bw && sample(BLACK, WHITE, mode, tmp);
               for (int i = 0; i < 3 && bw; i++)
                  bw = tmp.c[i][0] > 0.98f && tmp.c[i][1] > 0.98f && tmp.c[i][2] > 0.98f;
            }
            for (int mode : { 1, 6 })
            {
               bw = bw && sample(BLACK, WHITE, mode, tmp);
               for (int i = 0; i < 3 && bw; i++)
                  bw = std::fabs(tmp.c[i][0] - tmp.c[i][1]) < 0.02f && std::fabs(tmp.c[i][1] - tmp.c[i][2]) < 0.02f && std::fabs(tmp.c[i][0] - bn.c[i][0]) < 0.03f;
            }
            expect("parity: black into white changes only in normal darken and luminosity", bw && normalMoved);
            // Smudge paints the surface as it goes, so the live stroke already shows the mode it commits.
            {
               dragged(RED, BLUE, 0);
               BrushEngine::Brush b;
               b.mode = BrushEngine::kSmudge;
               b.size = 30.0f;
               b.smudgeMode = 1;
               b.spacing = 0.03f;   // several dabs over the short drag (the first dab only picks up)
               int diff = 255;
               bool changed = false;
               // Where the earlier drag left red fading into blue, so Darken has something to keep.
               const bool lv = liveVsCommit(sm, b, cx + 28.0f, cy, diff, changed);
               fprintf(stderr, "PROBE smudge live: ok %d changed %d diff %d\n", lv, changed, diff);
               expect("parity: the live stroke previews the mode", lv && changed && diff <= 2);
            }
            doc->RemoveLayer(sm);
         }
      }
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
   }
   // Bucket with a pattern (ledger-gaps Block B): the region fills with the tile aligned to the document, a red bar
   // bounds it, and a selection limits it. One undo step.
   {
      const size_t u0 = gUndoStack.size();
      PushUndoCheckpoint("Bucket pattern test");
      const int pl = doc->AddPaintLayer();
      const float redC[3] = { 1, 0, 0 };
      doc->SelectRect(100, 0, 120, (float)doc->Doc().h, Scene2DNode::kSelNew, 0, false);
      doc->FillPixels(pl, redC, 1.0f);
      doc->SelectRect(0, 0, 60, (float)doc->Doc().h, Scene2DNode::kSelNew, 0, false);
      sPatternPick = 0;   // Checker: 8 px squares
      UsePattern(doc);
      const bool filled = doc->BucketPattern(pl, 10, 4.5f, 1.0f, 0, true, false, 1.0f);
      std::vector<uint8_t> px;
      int pw = 0, ph = 0;
      const bool rd = doc->ReadPaint(pl, px, pw, ph) && pw == doc->Doc().w && px.size() >= (size_t)pw * ph * 4;
      auto at = [&](int x, int y) { return &px[((size_t)(ph - 1 - y) * pw + x) * 4]; };
      expect("Bucket pattern: the region takes the tile, aligned to the document",
             filled && rd && at(4, 4)[3] == 255 && at(12, 4)[3] == 255 && std::abs((int)at(4, 4)[0] - (int)at(12, 4)[0]) > 200);
      expect("Bucket pattern: the selection limits the fill", rd && at(80, 4)[3] == 0);
      expect("Bucket pattern: the red bar is left alone", rd && at(110, 4)[0] == 255 && at(110, 4)[1] == 0);
      doc->Deselect();
      expect("Bucket pattern: with no pattern loaded or a bad layer it is refused", !doc->BucketPattern(99999, 10, 4.5f, 1.0f, 0, true, false, 1.0f));
      while (gUndoStack.size() > u0)
         Undo();
      doc = FindDoc();
      if (doc == nullptr)
         return false;
      doc->Layers();
   }
   // Saved brush presets (ledger-gaps Block B): save appends at the end, the text round-trips, and previous / next
   // walk the built-in presets then the saved ones, wrapping.
   {
      {
         std::set<std::string> names;
         bool grouped = !BrushEngine::Presets().empty();
         for (const BrushEngine::Preset& p : BrushEngine::Presets())
            grouped = grouped && p.group != nullptr && p.group[0] != 0 && names.insert(p.name).second;
         expect("Presets: built-ins are grouped and unique", grouped);
      }
      const std::vector<UserPreset> keep = sUserPresets;
      const int keepPick = sUserPick, keepPickE = sUserPickErase, keepPreset = sBrushPreset, toolWas = sTool;
      const BrushEngine::Brush keepBrush = sBrush;
      sUserLoaded = true;
      sUserPresets.clear();
      sBrush.size = 37.0f;
      const int first = SaveUserPreset(sBrush, false);
      sBrush.size = 55.0f;
      const int second = SaveUserPreset(sBrush, false);
      expect("Presets: save appends at the end", first == 0 && second == 1 && sUserPresets[1].name == "Brush 2");
      sUserPresets[0].brush.hardness = 0.25f;
      ParseUserPresets(UserPresetText());
      expect("Presets: saved presets round-trip", sUserPresets.size() == 2 && sUserPresets[0].brush.size == 37.0f &&
                                                  sUserPresets[0].brush.hardness == 0.25f && sUserPresets[1].name == "Brush 2");
      sTool = kBrush;
      sUserPick = 1;
      sBrushPreset = -1;
      StepPreset(1);
      expect("Presets: next brush wraps from the last saved to the first built-in", sUserPick == -1 && sBrushPreset >= 0);
      StepPreset(-1);
      expect("Presets: previous brush wraps back to the last saved", sUserPick == 1 && sBrush.size == 55.0f);
      {
         // Capture boxes (PhotoCraft presets_save_captures_size_tool_settings_and_color_as_asked).
         sUserPresets.clear();
         const float fgWas[3] = { sFg[0], sFg[1], sFg[2] };
         sBrush.size = 40.0f;
         sBrush.opacity = 0.5f;
         sBrush.flow = 0.25f;
         sBrush.mode = BrushEngine::kMultiply;
         sBrush.pressureSize = false;
         sFg[0] = 1.0f, sFg[1] = 0.0f, sFg[2] = 0.0f;
         sSaveCapSize = sSaveCapTool = true, sSaveCapColour = false;
         const int legacy = SaveUserPreset(sBrush, false);
         sSaveCapSize = sSaveCapTool = false;
         const int bare = SaveUserPreset(sBrush, false);
         sSaveCapSize = sSaveCapTool = true, sSaveCapColour = true;
         const int red = SaveUserPreset(sBrush, false);
         sSaveCapColour = false;
         ParseUserPresets(UserPresetText());   // the boxes survive a reload
         auto other = [&]() {
            sBrush.size = 9.0f;
            sBrush.opacity = 1.0f;
            sBrush.flow = 1.0f;
            sBrush.mode = BrushEngine::kNormal;
            sBrush.pressureSize = true;
            sFg[0] = 0.0f, sFg[1] = 0.0f, sFg[2] = 1.0f;
         };
         other();
         PickUserPreset(legacy, sBrush);
         const bool all = sBrush.size == 40.0f && sBrush.opacity == 0.5f && sBrush.flow == 0.25f && sBrush.mode == BrushEngine::kMultiply &&
                          !sBrush.pressureSize && sFg[2] == 1.0f;
         other();
         PickUserPreset(bare, sBrush);
         const bool own = sBrush.size == 9.0f && sBrush.opacity == 1.0f && sBrush.flow == 1.0f && sBrush.mode == BrushEngine::kNormal &&
                          sBrush.pressureSize;
         other();
         PickUserPreset(red, sBrush);
         const bool colour = sFg[0] == 1.0f && sFg[2] == 0.0f && sBrush.size == 40.0f;
         std::copy(fgWas, fgWas + 3, sFg);
         fprintf(stderr, "PROBE preset captures: all %d own %d colour %d\n", (int)all, (int)own, (int)colour);
         expect("parity: presets save captures size tool settings and color as asked", all && own && colour);
         // Every built-in round-trips through the saved text, and every painting one paints.
         bool trip = true, paints = true;
         std::string bad;
         for (const auto& p : BrushEngine::Presets())
         {
            sUserPresets.clear();
            sUserPresets.push_back({ p.name, p.brush, p.brush.mode == BrushEngine::kErase });
            const std::string text = UserPresetText();
            ParseUserPresets(text);
            BrushEngine::Brush a = p.brush, b = sUserPresets.empty() ? BrushEngine::Brush() : sUserPresets[0].brush;
            std::vector<float> va, vb;
            std::vector<std::string> names;
            BrushFields(a, [&](const char* n, float* v, int c) { va.insert(va.end(), v, v + c); names.insert(names.end(), (size_t)c, n); });
            BrushFields(b, [&](const char*, float* v, int c) { vb.insert(vb.end(), v, v + c); });
            bool same = sUserPresets.size() == 1 && sUserPresets[0].name == p.name && va.size() == vb.size();
            std::string field;
            for (size_t k = 0; same && k < va.size(); k++)
            {
               same = std::fabs(va[k] - vb[k]) <= 1e-4f * std::max(1.0f, std::fabs(va[k]));
               if (!same)
                  field = names[k] + " " + std::to_string(va[k]) + " -> " + std::to_string(vb[k]);
            }
            if (!same && bad.empty())
               bad = std::string(p.name) + (field.empty() ? "" : " (" + field + ")");
            trip = trip && same;
            if (p.brush.mode == BrushEngine::kNormal && doc != nullptr)
            {
               const int pl = doc->AddPaintLayer();
               BrushEngine::Brush pb = p.brush;
               pb.color[0] = pb.color[1] = pb.color[2] = 0.2f;
               const float py = doc->Doc().h * 0.5f, px0 = doc->Doc().w * 0.25f;
               bool any = false;
               if (doc->BeginPaint(pl, 0, pb, px0, py, 0.8f))
               {
                  for (int k = 1; k < 20; k++)
                     doc->PaintTo(px0 + k * 8.0f, py, 0.8f);
                  doc->EndPaint();
                  float c[3] = {};
                  for (int k = 0; k < 20 && !any; k++)
                     any = doc->Pick(px0 + k * 8.0f, py, c, 9, pl);
               }
               if (!any && bad.empty())
                  bad = std::string(p.name) + " (paints nothing)";
               paints = paints && any;
               doc->RemoveLayer(pl);
            }
         }
         fprintf(stderr, "PROBE presets round trip: trip %d paints %d first bad '%s'\n", (int)trip, (int)paints, bad.c_str());
         expect("parity: presets render and round trip", trip && paints);
      }
      sUserPresets = keep;
      sUserPick = keepPick;
      sUserPickErase = keepPickE;
      sBrushPreset = keepPreset;
      sBrush = keepBrush;
      sTool = toolWas;
   }
   // H7 one source, many outputs: the still export and the Output node (which also feeds the loop render and a live
   // show) read the document's own frame; the written PNG holds exactly the live pixels.
   if (OutputNode* out = EnsureOutputImpl())
   {
      static int h7 = 7300000;
      doc->CookIfNeeded(++h7);
      out->CookIfNeeded(h7);
      std::vector<uint8_t> live, kept;
      int lw = 0, lh = 0;
      doc->ReadOutput(live, lw, lh);
      const std::string png = (std::filesystem::temp_directory_path() / "infinite_h7.png").string();
      ExportImage(out, png, 90, &kept);
      expect("H7: the Output node is the document's size", out->GetOutputWidth() == lw && out->GetOutputHeight() == lh && lw > 0);
      int worst = 0;
      if (kept.size() == live.size())
         for (size_t i = 0; i < live.size(); i++)
            worst = std::max(worst, std::abs((int)kept[i] - (int)live[i]));
      else
         worst = 999;
      std::vector<unsigned char> bytes;
      if (std::ifstream f{ png, std::ios::binary })
         bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
      int fw = 0, fh = 0, ch = 0, fileWorst = 999;
      if (unsigned char* img = bytes.empty() ? nullptr : stbi_load_from_memory(bytes.data(), (int)bytes.size(), &fw, &fh, &ch, 4))
      {
         if (fw == lw && fh == lh)
         {
            fileWorst = 0;
            for (int y = 0; y < fh; y++)   // the file is top row first, the read-back bottom row first
               for (int x = 0; x < fw * 4; x++)
                  fileWorst = std::max(fileWorst, std::abs((int)img[(size_t)y * fw * 4 + x] - (int)live[(size_t)(fh - 1 - y) * fw * 4 + x]));
         }
         stbi_image_free(img);
      }
      std::error_code ec;
      std::filesystem::remove(png, ec);
      printf("  H7 live vs export: Output node worst %d, PNG file worst %d (of 255)\n", worst, fileWorst);
      expect("H7: the export frame is the live frame", worst <= 2);   // 2: software GL rounds one step apart
      expect("H7: the written PNG is the live frame", fileWorst <= 2);
   }
   // H6 Audio Texture as a layer source: the 2D View takes it, and a tone on FFT bin 64 lights its spectrum column.
   {
      AudioTextureNode at;
      at.mode = AudioTextureNode::kModeSpectrum;
      at.GetAudioInput().Connect(&at);   // any source: the picture is read from what the sink was handed
      auto spectrumAt = [&](float cyclesPerSample, int frame) {
         std::vector<float> in(1024), outL(1024), outR(1024), px;
         for (int i = 0; i < 1024; i++)
            in[i] = cyclesPerSample > 0 ? 0.8f * std::sin(6.28318530718f * cyclesPerSample * (float)i) : 0.0f;
         float* inCh[1] = { in.data() };
         float* outCh[2] = { outL.data(), outR.data() };
         AudioBuffer ib{ inCh, 1, 1024 }, ob{ outCh, 2, 1024 };
         const AudioBuffer* ins[1] = { &ib };
         at.GetAudioNode()->ProcessBlock(ins, 1, ob);
         at.CookIfNeeded(frame);
         unsigned scratch = 0;
         const int w = at.GetOutputWidth(), h = at.GetOutputHeight();
         if (at.GetOutputTexture() == 0 || !GLUtil::ReadTexturePixels(scratch, at.GetOutputTexture(), w, h, px))
            px.clear();
         if (scratch != 0)
            glDeleteFramebuffers(1, &scratch);
         return std::make_pair(px, w);
      };
      const auto quiet = spectrumAt(0.0f, 1);
      const auto tone = spectrumAt(64.0f / 1024.0f, 2);
      auto col = [](const std::pair<std::vector<float>, int>& p, int x) {
         const int w = p.second;
         const size_t i = ((size_t)(w / 2) * w + x) * 4;
         return w > 0 && p.first.size() > i ? p.first[i] : -1.0f;
      };
      int peak = -1;
      float best = -1.0f;
      for (int x = 1; x < tone.second; x++)
         if (col(tone, x) > best)
         {
            best = col(tone, x);
            peak = x;
         }
      // Columns run on log frequency, 20 Hz..20 kHz: bin 64 (2756 Hz at 44.1 kHz) sits at column ~364.
      const int want = (int)std::lround(std::log((64.0f * 44100.0f / 1024.0f) / 20.0f) / std::log(1000.0f) * 511.0f);
      printf("  H6 audio texture: column %d quiet %.2f tone %.2f, brightest column %d\n", want, col(quiet, want), col(tone, want), peak);
      bool gate = false;
      {
         GraphNode probe;
         probe.node.reset(new AudioTextureNode());
         gate = View2DCanAdd(probe);
      }
      expect("H6: the 2D View takes an Audio Texture as a layer", gate);
      {
         GraphNode probe;   // H2: the one Prediction node with a picture is a layer (and so a mask) source
         probe.node.reset(new PredictiveColoringNode());
         expect("H2: the 2D View takes Predictive Coloring as a layer", View2DCanAdd(probe));
      }
      expect("H6: a tone lights its known spectrum pixel", col(tone, want) > col(quiet, want) + 0.3f && std::abs(peak - want) <= 1);
   }
   // H8 a layer as an output: a hidden red fill marked output reaches a cable on output 1, alone, and not the comp.
   {
      json out;
      std::string err;
      View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "add" }, { "kind", "fill" } },
                                                              { { "op", "set" }, { "layer", -1 }, { "values", { { "name", "h8" }, { "color", { 1, 0, 0, 1 } }, { "visible", false } } } } }) } },
                out, err);
      doc = FindDoc();
      Layer* h8 = doc != nullptr && out.value("ok", false) ? doc->FindLayer(out["ids"][0].get<int>()) : nullptr;
      if (h8 != nullptr)
      {
         h8->output = true;
         doc->Commit();
         const bool saved = doc->DocText().find("out " + std::to_string(h8->id) + "\n") != std::string::npos;
         ImageCable cable;
         cable.Connect(doc, 1);
         static int h8f = 7400000;
         const unsigned tex = cable.Pull(++h8f);
         std::vector<float> px, comp;
         unsigned scratch = 0;
         const int w = doc->GetOutputWidth(), h = doc->GetOutputHeight();
         const bool readA = tex != 0 && GLUtil::ReadTexturePixels(scratch, tex, w, h, px);
         const bool readB = GLUtil::ReadTexturePixels(scratch, doc->GetOutputTexture(), w, h, comp);
         if (scratch != 0)
            glDeleteFramebuffers(1, &scratch);
         const size_t mid = ((size_t)(h / 2) * w + w / 2) * 4;
         const bool red = readA && px.size() > mid + 3 && px[mid] > 0.9f && px[mid + 1] < 0.1f && px[mid + 3] > 0.9f;
         const bool notComp = readB && comp.size() > mid + 3 && !(comp[mid] > 0.9f && comp[mid + 1] < 0.1f);
         printf("  H8 outputs %d label '%s' layer px %.2f %.2f %.2f %.2f\n", doc->OutputCount(), doc->OutputLabel(1),
                red ? px[mid] : -1.0f, readA ? px[mid + 1] : -1.0f, readA ? px[mid + 2] : -1.0f, readA ? px[mid + 3] : -1.0f);
         expect("H8: a layer marked output adds a named output", doc->OutputCount() == 2 && std::string(doc->OutputLabel(1)) == "h8");
         expect("H8: the output flag is saved", saved);
         expect("H8: a cable on the layer output reads that layer alone", red);
         expect("H8: a hidden output layer stays out of the comp", notComp);
         doc->RemoveLayer(h8->id);
         doc->Commit();
         expect("H8: removing the layer removes the output", doc->OutputCount() == 1);
      }
      else
         expect("H8: setup", false);
   }
   // C: an effect node as a layer runs on the picture under it (Invert over red reads cyan), and only there.
   {
      json out;
      std::string err;
      GraphNode* inv = SpawnNode("invert", "Compositing", -4000.0f, -4000.0f);
      const int invIndex = inv != nullptr ? inv->index : -1;
      View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "add" }, { "kind", "fill" } },
                                                              { { "op", "set" }, { "layer", -1 }, { "values", { { "color", { 1, 0, 0, 1 } } } } },
                                                              { { "op", "add" }, { "kind", "node" }, { "node", invIndex } },
                                                              { { "op", "set" }, { "layer", -1 }, { "values", { { "below", true } } } } }) } },
                out, err);
      Scene2DNode* cd = FindDoc();
      const bool ok = cd != nullptr && out.value("ok", false) && out["ids"].size() >= 2;
      const Layer* fx = ok ? cd->FindLayer(out["ids"][1].get<int>()) : nullptr;
      std::vector<float> px;
      if (fx != nullptr)
      {
         static int cf = 7500000;
         cd->CookIfNeeded(++cf);
         unsigned scratch = 0;
         GLUtil::ReadTexturePixels(scratch, cd->GetOutputTexture(), cd->GetOutputWidth(), cd->GetOutputHeight(), px);
         if (scratch != 0)
            glDeleteFramebuffers(1, &scratch);
      }
      const size_t mid = cd != nullptr ? ((size_t)(cd->GetOutputHeight() / 2) * cd->GetOutputWidth() + cd->GetOutputWidth() / 2) * 4 : 0;
      const bool cyan = px.size() > mid + 2 && px[mid] < 0.1f && px[mid + 1] > 0.9f && px[mid + 2] > 0.9f;
      printf("  C effect layer: below=%d centre %.2f %.2f %.2f\n", fx != nullptr && fx->below ? 1 : 0, cyan || px.size() > mid + 2 ? px[mid] : -1.0f,
             px.size() > mid + 2 ? px[mid + 1] : -1.0f, px.size() > mid + 2 ? px[mid + 2] : -1.0f);
      expect("C: an effect node layer runs on the picture under it", fx != nullptr && fx->below && cyan);
      const bool saved = fx != nullptr && cd->DocText().find("below " + std::to_string(fx->id) + "\n") != std::string::npos;
      expect("C: the effect flag is saved", saved);
      ImageCable* in = inv != nullptr ? CableFor(*inv, 0) : nullptr;
      expect("C: the node's own input is left as it was", in != nullptr && !in->IsConnected());
      if (ok)
      {
         for (int k = 1; k >= 0; k--)
            cd->RemoveLayer(out["ids"][k].get<int>());
         cd->Commit();
      }
      if (invIndex >= 0)
         RemoveNodeByIndex(invIndex);
   }
   // D: the new colour adjustments land on a known pixel (red under Invert reads cyan, under Saturation 0 reads grey).
   {
      auto centreUnder = [&](const char* type, float amt) {
         json out;
         std::string err;
         View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "add" }, { "kind", "fill" } },
                                                                 { { "op", "set" }, { "layer", -1 }, { "values", { { "color", { 1, 0, 0, 1 } } } } },
                                                                 { { "op", "add" }, { "kind", "adjust" }, { "type", type } },
                                                                 { { "op", "set" }, { "layer", -1 }, { "values", { { "Amount", amt } } } } }) } },
                   out, err);
         std::vector<float> px;
         Scene2DNode* dd = FindDoc();
         if (dd == nullptr || !out.value("ok", false))
         {
            printf("  D %s: %s\n", type, err.c_str());
            return px;
         }
         static int df = 7600000;
         dd->CookIfNeeded(++df);
         unsigned scratch = 0;
         const int w = dd->GetOutputWidth(), h = dd->GetOutputHeight();
         std::vector<float> all;
         GLUtil::ReadTexturePixels(scratch, dd->GetOutputTexture(), w, h, all);
         if (scratch != 0)
            glDeleteFramebuffers(1, &scratch);
         const size_t mid = ((size_t)(h / 2) * w + w / 2) * 4;
         if (all.size() > mid + 2)
            px.assign(all.begin() + mid, all.begin() + mid + 3);
         for (int k = (int)out["ids"].size() - 1; k >= 0; k--)
            dd->RemoveLayer(out["ids"][k].get<int>());
         dd->Commit();
         return px;
      };
      const std::vector<float> inv = centreUnder("Invert", 1.0f), sat = centreUnder("Saturation", 0.0f), bri = centreUnder("Brightness", -1.0f);
      printf("  D adjust: invert %.2f %.2f %.2f  sat0 %.2f %.2f %.2f  bright-1 %.2f\n", inv.size() == 3 ? inv[0] : -1.0f, inv.size() == 3 ? inv[1] : -1.0f,
             inv.size() == 3 ? inv[2] : -1.0f, sat.size() == 3 ? sat[0] : -1.0f, sat.size() == 3 ? sat[1] : -1.0f, sat.size() == 3 ? sat[2] : -1.0f,
             bri.size() == 3 ? bri[0] : -1.0f);
      expect("D: Invert turns red cyan", inv.size() == 3 && inv[0] < 0.05f && inv[1] > 0.95f && inv[2] > 0.95f);
      expect("D: Saturation 0 turns red grey", sat.size() == 3 && std::fabs(sat[0] - sat[1]) < 0.02f && std::fabs(sat[1] - sat[2]) < 0.02f && sat[0] > 0.02f);
      // Photoshop's modern Brightness anchors black and white, so a full red channel stays full (Legacy would clip it to black).
      expect("D: Brightness -1 keeps a full red channel (modern, no clipping)", bri.size() == 3 && bri[0] > 0.98f);
   }
   // J: expand, contract, smooth and border change a 100 px square selection where they should.
   if (Scene2DNode* sd = FindDoc())
   {
      const int cx = sd->Doc().w / 2, cy = sd->Doc().h / 2;
      auto square = [&]() { sd->SelectRect((float)cx - 50, (float)cy - 50, (float)cx + 50, (float)cy + 50, Scene2DNode::kSelNew, 0.0f, false); };
      square();
      sd->ModifySelection(0, 10);
      const bool grew = sd->SelectionAt(cx - 56, cy) > 0.5f && sd->SelectionAt(cx - 64, cy) < 0.5f;
      square();
      sd->ModifySelection(1, 10);
      const bool shrank = sd->SelectionAt(cx - 44, cy) < 0.5f && sd->SelectionAt(cx - 36, cy) > 0.5f;
      square();
      sd->ModifySelection(3, 10);
      const bool ring = sd->SelectionAt(cx - 50, cy) > 0.5f && sd->SelectionAt(cx, cy) < 0.5f && sd->SelectionAt(cx - 70, cy) < 0.5f;
      square();
      sd->ModifySelection(2, 10);
      const bool round = sd->SelectionAt(cx, cy) > 0.5f && sd->SelectionAt(cx - 49, cy - 49) < 0.5f;
      sd->Deselect();
      expect("J: Expand grows the selection by its px", grew);
      expect("J: Contract shrinks it by its px", shrank);
      expect("J: Border is a ring on the edge", ring);
      expect("J: Smooth rounds the corners", round);
   }
   // L: Cmd-drag a corner distorts it alone, an edge skews both its corners, Alt+Shift on a corner mirrors (perspective).
   {
      json out;
      std::string err;
      View2DRpc({ { "op", "apply" }, { "calls", json::array({ { { "op", "add" }, { "kind", "text" } } }) } }, out, err);
      doc = FindDoc();
      Layer* lw = doc != nullptr && out.value("ok", false) ? doc->FindLayer(out["ids"][0].get<int>()) : nullptr;
      if (lw != nullptr)
      {
         sSel = { lw->id };
         auto drag = [&](int handle, bool persp, float dx, float dy) {
            Layer* l = doc->FindLayer(lw->id);
            l->warpOn = false;
            std::fill(l->warp, l->warp + 8, 0.0f);
            BeginOp(doc, 18, ImVec2(0, 0), nullptr);
            sOp.warpHandle = handle;
            sOp.perspective = persp;
            sOp.docStart = ImVec2(0, 0);
            WarpActive(doc, ToScreen(doc, dx, dy));
            sOp = Op();
            return *doc->FindLayer(lw->id);
         };
         const Layer a = drag(0, false, 30.0f, 20.0f);
         expect("L: a corner drag distorts that corner alone", a.warpOn && std::fabs(a.warp[0] - 30.0f) < 0.5f && std::fabs(a.warp[1] - 20.0f) < 0.5f
                && a.warp[2] == 0.0f && a.warp[4] == 0.0f && a.warp[6] == 0.0f);
         const Layer b = drag(1, false, 25.0f, 40.0f);   // top edge, axis-aligned: only the x part counts
         expect("L: an edge drag skews both its corners along it", std::fabs(b.warp[0] - 25.0f) < 0.5f && std::fabs(b.warp[2] - 25.0f) < 0.5f
                && std::fabs(b.warp[1]) < 0.5f && b.warp[4] == 0.0f);
         const Layer c = drag(0, true, 15.0f, 2.0f);
         expect("L: perspective mirrors the partner corner", std::fabs(c.warp[0] - 15.0f) < 0.5f && std::fabs(c.warp[2] + 15.0f) < 0.5f);
         doc->RemoveLayer(lw->id);
         doc->Commit();
      }
      else
         expect("L: setup", false);
   }
   // Block 4 bug hunt: Esc cancels a drag, a click is no crop box, Delete clears, a document switch drops edit state.
   {
      const int id = doc->AddPaintLayer();
      stroke(id, W * 0.4f, H * 0.4f, W * 0.6f, H * 0.4f);
      doc->Commit();
      sSel = { id };
      const Layer was = *doc->FindLayer(id);
      const size_t depth = gUndoStack.size();
      sOp = Op();
      sOp.kind = 1;
      sOp.before = { was };
      sOp.l0 = was;
      sOp.undo0 = depth;
      PushUndoCheckpoint("Move");
      doc->FindLayer(id)->x += 40.0f;
      const bool cancelled = CancelOp(doc);
      expect("Esc puts a dragged layer back", cancelled && doc->FindLayer(id)->x == was.x && sOp.kind == 0);
      expect("Esc drops the drag's undo step", gUndoStack.size() == depth);

      const float crop[4] = { 10, 10, 100, 80 };
      std::copy(crop, crop + 4, sCrop);
      sOp.kind = 5;
      std::copy(crop, crop + 4, sOp.cropWas);
      sCrop[2] = 11.0f;
      expect("a crop box under 2 px is no box", !CropBoxOk());
      CancelOp(doc);
      expect("Esc restores the crop box", sCrop[2] == 100.0f && CropBoxOk());

      const float z = sZoom;
      const ImVec2 pan = sPan;
      sOp.kind = 19;
      sOp.zoom0 = z;
      sOp.pan0 = pan;
      sZoom = z * 3.0f;
      CancelOp(doc);
      expect("Esc restores the zoom", sZoom == z && sPan.x == pan.x);

      const std::vector<uint8_t> full = picture(doc);
      doc->SelectRect(W * 0.3f, H * 0.3f, W * 0.5f, H * 0.5f, 0, 0.0f, false);
      const bool cleared = ClearOrFill(doc, 0);
      const std::vector<uint8_t> cut = picture(doc);
      expect("Delete clears inside the selection", cleared && cut != full);
      doc->Deselect();
      const bool filled = ClearOrFill(doc, 4);
      expect("Fill covers the layer", filled && picture(doc) != cut);
      doc->quickMask = true;
      expect("no clear while Quick Mask is on", !ClearOrFill(doc, 0));
      doc->quickMask = false;

      sCropOn = true;
      sTextEdit = id;
      sOp.kind = 3;
      OnDocSwitch(doc);
      expect("a document switch drops crop, text edit and drag", !sCropOn && sTextEdit == 0 && sOp.kind == 0);
      doc->RemoveLayer(id);
      doc->Commit();

      // Eraser on a group acts on every paint layer inside it in one undo step,
      // and on an empty group shows the "Pick a layer" note.
      {
         const int ga = doc->AddPaintLayer();
         const int gb = doc->AddPaintLayer();
         BrushEngine::Brush fill;
         fill.size = 80.0f;
         fill.color[0] = 0.9f;
         if (doc->BeginPaint(ga, 0, fill, W * 0.5f, H * 0.5f, 1.0f))
            doc->EndPaint();
         if (doc->BeginPaint(gb, 0, fill, W * 0.5f, H * 0.5f, 1.0f))
            doc->EndPaint();
         const int grp = doc->GroupLayers({ ga, gb });
         doc->Commit();
         SelectOnly(grp);
         const std::vector<uint8_t> beforeGrp = picture(doc);
         const size_t u0Grp = gUndoStack.size();
         const int prevTool = sTool;
         sTool = kEraser;
         BeginStroke(doc, ImVec2(W * 0.5f, H * 0.5f), false);
         EndStroke(doc);
         const std::vector<uint8_t> afterGrp = picture(doc);
         expect("eraser on a group changes pixels", afterGrp != beforeGrp);
         expect("eraser on a group pushes one undo step", gUndoStack.size() == u0Grp + 1);
         Undo();
         doc = FindDoc();
         expect("eraser on a group undoes in one step", doc != nullptr && picture(doc) == beforeGrp);
         doc->RemoveLayer(grp);
         const int emptyGrp = doc->AddLayer(Kind::Group, 0).id;
         doc->Commit();
         SelectOnly(emptyGrp);
         sGroupPickAsk = -10.0;
         BeginStroke(doc, ImVec2(W * 0.5f, H * 0.5f), false);
         expect("eraser on an empty group sets Pick a layer note", ImGui::GetTime() - sGroupPickAsk < 1.0);
         sTool = prevTool;
         doc->RemoveLayer(emptyGrp);
         doc->Commit();
      }
   }
   // Layer clipboard (bug 2026-12-12: copying a vector or text layer and pasting brought back an old picture copied
   // in another app, every time). Copy puts the layers on the system clipboard too and Paste takes whichever came
   // last: a copy here pastes as the same kind of layer, a picture copied elsewhere after it pastes as a picture.
   // The system clipboard is the stand-in (sFakeOsClip); the person's own is never touched.
   {
      auto pngOf = [](uint8_t r, uint8_t g, uint8_t b) {
         std::vector<uint8_t> px(8 * 8 * 4), png;
         for (size_t i = 0; i < px.size(); i += 4)
            px[i] = r, px[i + 1] = g, px[i + 2] = b, px[i + 3] = 255;
         stbi_write_png_to_func([](void* ctx, void* data, int size) {
            auto* out = static_cast<std::vector<uint8_t>*>(ctx);
            out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
         }, &png, 8, 8, 4, px.data(), 8 * 4);
         return png;
      };
      const std::vector<uint8_t> painting = pngOf(200, 120, 60), later = pngOf(20, 60, 200);
      sFakeOsClip = FakeOsClip();
      sFakeOsClip.on = true;
      sFakeOsClip.png = painting;   // a picture copied in another app before anything here
      sFakeOsClip.count++;
      sClip.clear();
      doc->Deselect();
      // One layer of each kind.
      const int pl = doc->AddPaintLayer();
      stroke(pl, W * 0.1f, H * 0.1f, W * 0.3f, H * 0.3f);
      const int vl = doc->AddVectorLayer();
      if (Layer* v = doc->FindLayer(vl))
      {
         Scene2DNode::Shape sh;
         sh.type = Scene2DNode::Shape::kRect;
         sh.x0 = W * 0.4f, sh.y0 = H * 0.1f, sh.x1 = W * 0.6f, sh.y1 = H * 0.3f;
         v->shapes.push_back(sh);
      }
      const int tl = doc->AddTextLayer("Copy me", W * 0.5f, H * 0.6f, 0.0f);
      int al = 0;
      {
         Layer& a = doc->AddLayer(Kind::Adjust, 0);
         a.adjType = Scene2DNode::kAdjInvert;
         al = a.id;
      }
      const int ga = doc->AddPaintLayer(), gb = doc->AddPaintLayer();
      stroke(ga, W * 0.7f, H * 0.7f, W * 0.8f, H * 0.8f);
      const int gl = doc->GroupLayers({ ga, gb });
      const int ml = doc->AddPaintLayer();
      stroke(ml, W * 0.2f, H * 0.7f, W * 0.3f, H * 0.8f);
      doc->AddPixelMask(ml);
      if (Layer* m = doc->FindLayer(ml))
         m->effects.push_back(NewNativeEffect(Scene2DNode::kAdjInvert));
      doc->Commit();
      auto childCount = [&](int id) {
         int n = 0;
         for (const Layer& l : doc->Layers())
            n += l.parent == id ? 1 : 0;
         return n;
      };
      auto copyPaste = [&](int id) {
         SelectOnly(id);
         sPending.what = Pending::Copy;
         RunPending(doc);
         sPending.what = Pending::Paste;
         RunPending(doc);
         doc->Commit();
         const Layer* p = Active(doc);
         return p != nullptr && p->id != id ? p->id : 0;
      };
      std::vector<int> made;
      struct Case { const char* what; int id; bool shows; };
      const Case cases[] = { { "pixel", pl, true }, { "vector", vl, true }, { "text", tl, true }, { "adjustment", al, false },
                             { "group", gl, true }, { "masked pixel with effects", ml, true } };
      for (const Case& c : cases)
      {
         sFakeOsClip.png = painting;   // the reported case: an older picture sits on the clipboard at each copy
         sFakeOsClip.count++;
         const int nid = copyPaste(c.id);
         const Layer* src = doc->FindLayer(c.id);   // found after the paste: it grows the layer list
         const Layer* dst = doc->FindLayer(nid);
         bool same = src != nullptr && dst != nullptr && dst->kind == src->kind && dst->name != "Pasted";
         if (same && src->kind == Kind::Vector)
            same = dst->shapes.size() == src->shapes.size();
         if (same && src->kind == Kind::Text)
            same = dst->text == src->text;
         if (same && src->kind == Kind::Adjust)
            same = dst->adjType == src->adjType;
         if (same && src->kind == Kind::Group)
            same = childCount(nid) == childCount(c.id);
         if (same && src->HasPixelMask())
            same = dst->HasPixelMask() && dst->effects.size() == src->effects.size();
         const bool others = !c.shows || (sFakeOsClip.png != painting && !sFakeOsClip.png.empty());
         std::fprintf(stderr, "PROBE layer clipboard %s: kind %d -> %d, other apps get a picture %d\n", c.what,
                      src != nullptr ? (int)src->kind : -1, dst != nullptr ? (int)dst->kind : -1, (int)others);
         expect((std::string("clipboard: copying a ") + c.what + " layer pastes the same layer, not an older picture").c_str(),
                same && others);
         if (nid != 0)
            made.push_back(nid);
      }
      // A picture copied in another app after the copy here is newer: it pastes as a picture.
      SelectOnly(vl);
      sPending.what = Pending::Copy;
      RunPending(doc);
      sFakeOsClip.png = later;
      sFakeOsClip.count++;
      sPending.what = Pending::Paste;
      RunPending(doc);
      const Layer* pic = Active(doc);
      expect("clipboard: a picture copied elsewhere after a layer copy pastes as a picture",
             pic != nullptr && pic->kind == Kind::Paint && pic->name == "Pasted");
      if (pic != nullptr && pic->id != vl)
         made.push_back(pic->id);
      // ...and the next copy here wins again over that picture.
      const int again = copyPaste(tl);
      const Layer* againL = doc->FindLayer(again);
      expect("clipboard: copying a layer after that takes over from the picture again",
             againL != nullptr && againL->kind == Kind::Text);
      if (again != 0)
         made.push_back(again);
      // A clipboard manager writing our own picture back changes the count but not the picture: still our layers.
      sFakeOsClip.count++;
      const int back = copyPaste(vl);
      sFakeOsClip.count++;
      sPending.what = Pending::Paste;
      RunPending(doc);
      const Layer* backL = Active(doc);
      expect("clipboard: our own picture put back on the clipboard still pastes our layers",
             back != 0 && backL != nullptr && backL->kind == Kind::Vector);
      if (back != 0)
         made.push_back(back);
      if (backL != nullptr && backL->id != back && backL->id != vl)
         made.push_back(backL->id);
      // The copy could not write (no clipboard tool): the older picture still there is not newer than the copy.
      sFakeOsClip.png = painting;
      sFakeOsClip.count++;
      sFakeOsClip.refuse = true;
      const int stale = copyPaste(vl);
      expect("clipboard: an older picture left on the clipboard never wins over a newer layer copy",
             doc->FindLayer(stale) != nullptr && doc->FindLayer(stale)->kind == Kind::Vector);
      if (stale != 0)
         made.push_back(stale);
      sFakeOsClip.refuse = false;
      // No change count (Linux): the picture's bytes decide, both ways.
      sFakeOsClip.noCount = true;
      sFakeOsClip.png = painting;
      const int lin = copyPaste(tl);
      const bool linOurs = doc->FindLayer(lin) != nullptr && doc->FindLayer(lin)->kind == Kind::Text;
      if (lin != 0)
         made.push_back(lin);
      sFakeOsClip.png = later;
      sPending.what = Pending::Paste;
      RunPending(doc);
      const Layer* linPic = Active(doc);
      expect("clipboard: without a change count the newer of the copy and the picture still wins",
             linOurs && linPic != nullptr && linPic->name == "Pasted");
      if (linPic != nullptr && linPic->name == "Pasted")
         made.push_back(linPic->id);
      sFakeOsClip.noCount = false;
      // A pixel selection copies its pixels, as before, and pastes them in place on a pixel layer.
      doc->SelectRect(W * 0.1f, H * 0.1f, W * 0.3f, H * 0.3f, Scene2DNode::kSelNew, 0, false);
      SelectOnly(pl);
      sPending.what = Pending::Copy;
      RunPending(doc);
      const bool pixClip = sClip.size() == 1 && sClip[0].kind == Kind::Paint;
      doc->Deselect();
      sPending.what = Pending::Paste;
      RunPending(doc);
      const Layer* pixL = Active(doc);
      expect("clipboard: copying a pixel selection still pastes those pixels as a layer",
             pixClip && pixL != nullptr && pixL->id != pl && pixL->kind == Kind::Paint && pixL->name != "Pasted");
      if (pixL != nullptr && pixL->id != pl)
         made.push_back(pixL->id);
      for (int id : made)
         if (doc->FindLayer(id) != nullptr)
            doc->RemoveLayer(id);
      for (int id : { pl, vl, tl, al, gl, ml })
         if (doc->FindLayer(id) != nullptr)
            doc->RemoveLayer(id);
      doc->Deselect();
      doc->Commit();
      sClip.clear();
      sFakeOsClip = FakeOsClip();
      sOsClipHash = sOsOwnHash = 0;
      sOsClipCount = 0;
   }
   return false;
   return true;
}
} // namespace app
