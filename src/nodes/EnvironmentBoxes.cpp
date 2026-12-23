// The HDRI node's softboxes: lights painted into the environment as it is made, no picture file involved.
//
// Each is a flat panel seen from the middle of the scene: a direction, a width and height in degrees, a roll about that
// direction, a colour and a power (linear light, 1 = a white wall's worth). It covers what is behind it, as a real one
// does, and later ones cover earlier ones. The edge is worked out per texel from the panel's own outline and is never
// sharper than the texels are, so a slow sweep moves smoothly instead of stepping from texel to texel.
#include "EnvironmentNode.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <thread>

const char* EnvironmentNode::Softbox::Key(int box, int field)
{
   static const std::vector<std::string> kKeys = [] {
      static const char* const kFields[kFieldCount] = { "Azimuth", "Elevation", "Width", "Height", "Power", "Softness", "Roll", "Color" };
      std::vector<std::string> v;
      for (int b = 0; b < kMaxBoxes; b++)
         for (const char* f : kFields)
            v.push_back("box" + std::to_string(b + 1) + f);
      return v;
   }();
   return kKeys[(size_t)(box * kFieldCount + field)].c_str();
}

bool EnvironmentNode::BoxesChanged() const
{
   if (std::clamp(boxes, 0, kMaxBoxes) != mPaintedCount)
      return true;
   for (int i = 0; i < mPaintedCount; i++)
      if (!(box[i] == mPainted[i]))
         return true;
   return false;
}

void EnvironmentNode::PaintBoxes(std::vector<float>& px, int& w, int& h)
{
   mPaintedCount = std::clamp(boxes, 0, kMaxBoxes);
   std::copy(box, box + kMaxBoxes, mPainted);
   if (mPaintedCount == 0)
      return;

   // Every size up to a 2048 wide sky is what the renderer reads, so a bigger file is averaged down to that and a
   // smaller one, or the sky or nothing, is spread out to it: a panel's edge needs the texels.
   const int tw = 2048, th = 1024;
   if (w != tw || h != th)
   {
      std::vector<float> to((size_t)tw * th * 3);
      const double sx = (double)w / tw, sy = (double)h / th;
      for (int y = 0; y < th; y++)
         for (int x = 0; x < tw; x++)
         {
            float* o = &to[((size_t)y * tw + x) * 3];
            if (sx <= 1.0 && sy <= 1.0)
            {
               const double fx = (x + 0.5) * sx - 0.5, fy = std::clamp((y + 0.5) * sy - 0.5, 0.0, (double)(h - 1));
               const int x0 = (int)std::floor(fx), y0 = (int)fy, y1 = std::min(y0 + 1, h - 1);
               const float ax = (float)(fx - x0), ay = (float)(fy - y0);
               const int xa = ((x0 % w) + w) % w, xb = (xa + 1) % w;
               for (int k = 0; k < 3; k++)
               {
                  auto at = [&](int i, int j) { return px[((size_t)j * w + i) * 3 + k]; };
                  o[k] = (at(xa, y0) * (1 - ax) + at(xb, y0) * ax) * (1 - ay) + (at(xa, y1) * (1 - ax) + at(xb, y1) * ax) * ay;
               }
               continue;
            }
            const int x0 = std::min((int)(x * sx), w - 1), x1 = std::clamp((int)((x + 1) * sx), x0 + 1, w);
            const int y0 = std::min((int)(y * sy), h - 1), y1 = std::clamp((int)((y + 1) * sy), y0 + 1, h);
            double s[3] = { 0, 0, 0 };
            for (int j = y0; j < y1; j++)
               for (int i = x0; i < x1; i++)
                  for (int k = 0; k < 3; k++)
                     s[k] += px[((size_t)j * w + i) * 3 + k];
            for (int k = 0; k < 3; k++)
               o[k] = (float)(s[k] / ((double)(x1 - x0) * (y1 - y0)));
         }
      px.swap(to);
      w = tw;
      h = th;
   }

   const float kPi = 3.14159265f, texel = 2.0f * kPi / (float)w;
   for (int b = 0; b < mPaintedCount; b++)
   {
      const Softbox& s = box[b];
      const float az = s.azimuth * kPi / 180.0f, el = std::clamp(s.elevation, -90.0f, 90.0f) * kPi / 180.0f, ro = s.roll * kPi / 180.0f;
      const float F[3] = { std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az) };
      const float R0[3] = { -std::sin(az), 0.0f, std::cos(az) };
      const float U0[3] = { -std::sin(el) * std::cos(az), std::cos(el), -std::sin(el) * std::sin(az) };
      float R[3], U[3];
      for (int k = 0; k < 3; k++)
      {
         R[k] = R0[k] * std::cos(ro) + U0[k] * std::sin(ro);
         U[k] = U0[k] * std::cos(ro) - R0[k] * std::sin(ro);
      }
      const float hw = std::tan(std::clamp(s.width, 0.1f, 170.0f) * kPi / 360.0f), hh = std::tan(std::clamp(s.height, 0.1f, 170.0f) * kPi / 360.0f);
      const float fade = std::clamp(s.softness, 0.0f, 1.0f) * std::min(hw, hh);
      float light[3];
      for (int k = 0; k < 3; k++)
      {
         const float c = std::clamp(s.colour[k], 0.0f, 1.0f);
         light[k] = (c < 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f)) * std::max(s.power, 0.0f);
      }
      // The cap of sky it can reach, so a small light costs little.
      const float reach = std::atan(std::sqrt(hw * hw + hh * hh)) + 3.0f * texel;
      const int r0 = std::clamp((int)std::floor((kPi * 0.5f - el - reach) / kPi * h), 0, h), r1 = std::clamp((int)std::ceil((kPi * 0.5f - el + reach) / kPi * h), 0, h);
      auto rows = [&](int from, int to)
      {
         for (int r = from; r < to; r++)
         {
            const float t = kPi * ((float)r + 0.5f) / (float)h, st = std::sin(t), ct = std::cos(t);
            for (int c = 0; c < w; c++)
            {
               const float p = 2.0f * kPi * (((float)c + 0.5f) / (float)w - 0.5f);
               const float d[3] = { st * std::cos(p), ct, st * std::sin(p) };
               const float f = d[0] * F[0] + d[1] * F[1] + d[2] * F[2];
               if (f <= 1e-3f)
                  continue;
               const float x = std::fabs(d[0] * R[0] + d[1] * R[1] + d[2] * R[2]) / f, y = std::fabs(d[0] * U[0] + d[1] * U[1] + d[2] * U[2]) / f;
               // Distance in from the outline; a soft edge has round corners, as a diffuser's falloff has.
               const float aa = 0.75f * texel * std::min(1.0f / (f * f), 1.0f + hw * hw + hh * hh), e = fade + aa;
               const float ix = std::max(0.0f, x - (hw - fade)), iy = std::max(0.0f, y - (hh - fade));
               const float in = 1.0f - (std::sqrt(ix * ix + iy * iy) + aa) / (e + aa);
               if (in <= 0.0f)
                  continue;
               const float q = std::min(in, 1.0f), m = q * q * (3.0f - 2.0f * q);
               float* o = &px[((size_t)r * w + c) * 3];
               for (int k = 0; k < 3; k++)
                  o[k] += (light[k] - o[k]) * m;
            }
         }
      };
      const int n = std::clamp((int)std::thread::hardware_concurrency(), 1, 8), span = r1 - r0;
      if (span <= 0)
         continue;
      std::vector<std::thread> crew;
      for (int i = 1; i < n; i++)
         crew.emplace_back(rows, r0 + span * i / n, r0 + span * (i + 1) / n);
      rows(r0, r0 + span / n);
      for (std::thread& t : crew)
         t.join();
   }
}
