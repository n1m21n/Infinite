#include "CameraFit.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
   constexpr int kDirs = 200; // over half a sphere; each gives its two ends

   const std::vector<std::array<float, 3>>& Dirs()
   {
      static const std::vector<std::array<float, 3>> dirs = []
      {
         std::vector<std::array<float, 3>> d;
         for (int i = 0; i < kDirs; i++)
         {
            const float z = (i + 0.5f) / kDirs, r = std::sqrt(1.0f - z * z), a = 2.39996323f * i;
            d.push_back({ r * std::cos(a), r * std::sin(a), z });
         }
         return d;
      }();
      return dirs;
   }

   float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
   void Cross(const float* a, const float* b, float* o)
   {
      o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
   }
   bool Unit(float* a)
   {
      const float l = std::sqrt(Dot(a, a));
      if (!(l > 1e-6f))
         return false;
      for (int k = 0; k < 3; k++) a[k] /= l;
      return true;
   }
}

void CameraFit::Outline(const float* xyz, size_t count, size_t stride, std::vector<float>& out)
{
   if (count <= (size_t)kDirs * 2)
   {
      for (size_t i = 0; i < count; i++)
      {
         const float* p = xyz + i * stride;
         if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]))
            out.insert(out.end(), p, p + 3);
      }
      return;
   }
   std::vector<size_t> pick;
   for (const auto& d : Dirs())
   {
      float lo = 1e30f, hi = -1e30f;
      size_t a = 0, b = 0;
      for (size_t i = 0; i < count; i++)
      {
         const float v = Dot(xyz + i * stride, d.data());
         if (v < lo) { lo = v; a = i; }
         if (v > hi) { hi = v; b = i; }
      }
      if (lo <= hi) { pick.push_back(a); pick.push_back(b); }
   }
   std::sort(pick.begin(), pick.end());
   pick.erase(std::unique(pick.begin(), pick.end()), pick.end());
   for (const size_t i : pick)
      out.insert(out.end(), xyz + i * stride, xyz + i * stride + 3);
}

bool CameraFit::Solve(const std::vector<float>& points, const Want& want, float eye[3], Mat4& view, Mat4& proj)
{
   const size_t n = points.size() / 3;
   if (n == 0)
      return false;
   float r[3] = { view.m[0], view.m[4], view.m[8] }, u[3] = { view.m[1], view.m[5], view.m[9] }, f[3] = { -view.m[2], -view.m[6], -view.m[10] };
   const float cx = want.x * 2.0f - 1.0f, cy = 1.0f - want.y * 2.0f, fill = std::clamp(want.fill, 0.01f, 10.0f);
   const bool ortho = proj.m[11] == 0.0f;
   float m0 = proj.m[0], m5 = proj.m[5];
   if (!(m0 > 0.0f) || !(m5 > 0.0f))
      return false;

   // The points along the camera's own axes, and the frame's extent of them seen from (ex, ey, ez).
   std::vector<float> q(n * 3);
   auto turn = [&]
   {
      for (size_t i = 0; i < n; i++)
      {
         const float* p = &points[i * 3];
         q[i * 3] = Dot(p, r); q[i * 3 + 1] = Dot(p, u); q[i * 3 + 2] = Dot(p, f);
      }
   };
   struct Seen { float midX, midY, size, depth; };
   auto look = [&](float ex, float ey, float ez)
   {
      float lx = 1e30f, hx = -1e30f, ly = 1e30f, hy = -1e30f, sum = 0.0f;
      for (size_t i = 0; i < n; i++)
      {
         const float d = q[i * 3 + 2] - ez, w = ortho ? 1.0f : 1.0f / std::max(d, 1e-9f);
         const float x = (q[i * 3] - ex) * m0 * w, y = (q[i * 3 + 1] - ey) * m5 * w;
         lx = std::min(lx, x); hx = std::max(hx, x); ly = std::min(ly, y); hy = std::max(hy, y);
         sum += d;
      }
      const float sx = ortho ? proj.m[12] : -proj.m[8], sy = ortho ? proj.m[13] : -proj.m[9]; // the lens shift
      return Seen{ (lx + hx) * 0.5f + sx, (ly + hy) * 0.5f + sy, std::max(hx - lx, hy - ly) * 0.5f, sum / (float)n };
   };
   turn();
   float ex = Dot(eye, r), ey = Dot(eye, u), ez = Dot(eye, f), front = 1e30f, back = -1e30f;
   auto span = [&]
   {
      front = 1e30f; back = -1e30f;
      for (size_t i = 0; i < n; i++) { front = std::min(front, q[i * 3 + 2]); back = std::max(back, q[i * 3 + 2]); }
   };
   span();

   if (ortho)
   {
      const float k = fill / std::max(look(ex, ey, ez).size, 1e-9f);
      m0 *= k; m5 *= k;
      proj.m[0] = m0; proj.m[5] = m5;
      const Seen s = look(ex, ey, ez);
      ex += (s.midX - cx) / m0;
      ey += (s.midY - cy) / m5;
      ez = std::min(ez, front - (back - front) * 0.1f - 0.1f);
   }
   else if (!want.zoom)
   {
      float wide = back - front;
      for (int a = 0; a < 2; a++)
      {
         float lo = 1e30f, hi = -1e30f;
         for (size_t i = 0; i < n; i++) { lo = std::min(lo, q[i * 3 + a]); hi = std::max(hi, q[i * 3 + a]); }
         wide = std::max(wide, hi - lo);
      }
      wide = std::max(wide, 1e-6f);
      // Nearer is bigger, so the gap in front of the points halves its way to the wanted size, the middle put in
      // place at every gap tried. Sliding the camera moves every point the same way, so halving finds the spot.
      auto centre = [&](float at)
      {
         float sizes[2] = { 0.0f, 0.0f };
         for (int a = 0; a < 2; a++)
         {
            const float m = a == 0 ? m0 : m5, t = ((a == 0 ? cx : cy) + proj.m[8 + a]) / m;
            float lo = 1e30f, hi = -1e30f;
            for (size_t i = 0; i < n; i++)
            {
               const float v = q[i * 3 + a] - t * (q[i * 3 + 2] - at);
               lo = std::min(lo, v); hi = std::max(hi, v);
            }
            for (int step = 0; step < 26; step++)
            {
               const float e = (lo + hi) * 0.5f;
               float l = 1e30f, h = -1e30f;
               for (size_t i = 0; i < n; i++)
               {
                  const float v = (q[i * 3 + a] - e) / (q[i * 3 + 2] - at);
                  l = std::min(l, v); h = std::max(h, v);
               }
               ((l + h) * 0.5f > t ? lo : hi) = e;
               sizes[a] = (h - l) * 0.5f * m;
            }
            (a == 0 ? ex : ey) = (lo + hi) * 0.5f;
         }
         return std::max(sizes[0], sizes[1]);
      };
      float lo = std::log(wide * 1e-3f), hi = std::log(wide * 1e4f);
      for (int i = 0; i < 32; i++)
      {
         const float mid = (lo + hi) * 0.5f;
         (centre(front - std::exp(mid)) > fill ? lo : hi) = mid;
      }
      ez = front - std::exp((lo + hi) * 0.5f);
      centre(ez);
   }
   else
   {
      // The horizon keeps its tilt while the camera turns: measured against the level camera looking the same way.
      const float up[3] = { 0.0f, 1.0f, 0.0f };
      float lr[3], lu[3];
      Cross(f, up, lr);
      const bool level = Unit(lr);
      float tilt = 0.0f;
      if (level)
      {
         Cross(lr, f, lu);
         tilt = std::atan2(Dot(u, lr), Dot(u, lu));
      }
      // Starts by facing the middle, so nothing is behind the camera.
      for (int i = 0; i < 40; i++)
      {
         float to[3];
         if (i == 0)
         {
            float mid[3] = { 0, 0, 0 };
            for (size_t p = 0; p < n; p++)
               for (int k = 0; k < 3; k++) mid[k] += points[p * 3 + k] / (float)n;
            for (int k = 0; k < 3; k++) to[k] = mid[k] - eye[k];
         }
         else
         {
            const Seen s = look(ex, ey, ez);
            const float k = std::clamp(fill / std::max(s.size, 1e-9f), 0.25f, 4.0f);
            const float was[2] = { std::atan((s.midX + proj.m[8]) / m0), std::atan((s.midY + proj.m[9]) / m5) };
            m0 = std::clamp(m0 * k, 0.02f, 5000.0f);
            m5 = std::clamp(m5 * k, 0.02f, 5000.0f);
            const float now[2] = { std::atan((cx + proj.m[8]) / m0), std::atan((cy + proj.m[9]) / m5) };
            const float a = std::tan(std::clamp(was[0] - now[0], -1.2f, 1.2f)), b = std::tan(std::clamp(was[1] - now[1], -1.2f, 1.2f));
            for (int c = 0; c < 3; c++) to[c] = f[c] + r[c] * a + u[c] * b;
         }
         if (!Unit(to))
            return false;
         for (int k = 0; k < 3; k++) f[k] = to[k];
         float side[3];
         Cross(f, up, side);
         if (level && Unit(side))
         {
            Cross(side, f, lu);
            for (int k = 0; k < 3; k++) u[k] = lu[k] * std::cos(tilt) + side[k] * std::sin(tilt);
            Cross(f, u, r);
         }
         else
         {
            Cross(f, u, r);
            if (!Unit(r))
               return false;
            Cross(r, f, u);
         }
         turn();
         ex = Dot(eye, r); ey = Dot(eye, u); ez = Dot(eye, f);
      }
      proj.m[0] = m0; proj.m[5] = m5;
      span();
   }

   for (int k = 0; k < 3; k++)
   {
      eye[k] = r[k] * ex + u[k] * ey + f[k] * ez;
      view.m[k * 4] = r[k]; view.m[k * 4 + 1] = u[k]; view.m[k * 4 + 2] = -f[k];
   }
   view.m[12] = -ex; view.m[13] = -ey; view.m[14] = ez;
   if (!ortho)
   {
      // Near and far keep to the camera's own unless they would cut the object.
      const float a = proj.m[10], b = proj.m[14], near0 = b / (a - 1.0f), far0 = b / (a + 1.0f);
      const float nearZ = std::min(near0, std::max((front - ez) * 0.5f, 1e-5f)), farZ = std::max(far0, (back - ez) * 1.5f);
      if (nearZ != near0 || farZ != far0)
      {
         proj.m[10] = (farZ + nearZ) / (nearZ - farZ);
         proj.m[14] = 2.0f * farZ * nearZ / (nearZ - farZ);
      }
   }
   return true;
}
