#include "StepImport.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string_view>
#include <thread>
#include <unordered_map>

#include "AssetCache.h"
#include "PlanarMesh.h"
#include "platform/AppPaths.h"

// Written from the published format (ISO 10303-21 text, 10303-42 geometry) and checked against files from two CAD kernels.
namespace
{
   constexpr double kPi = 3.14159265358979323846, kTau = 2 * kPi, kInf = 1e300;

   struct V3
   {
      double x = 0, y = 0, z = 0;
      V3 operator+(const V3& o) const { return { x + o.x, y + o.y, z + o.z }; }
      V3 operator-(const V3& o) const { return { x - o.x, y - o.y, z - o.z }; }
      V3 operator*(double s) const { return { x * s, y * s, z * s }; }
   };
   double Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   V3 Cross(const V3& a, const V3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
   double Len(const V3& a) { return std::sqrt(Dot(a, a)); }
   V3 Unit(const V3& a, const V3& other = { 0, 0, 1 })
   {
      const double l = Len(a);
      return l > 1e-300 ? a * (1 / l) : other;
   }

   struct Frame
   {
      V3 o, x{ 1, 0, 0 }, y{ 0, 1, 0 }, z{ 0, 0, 1 };
      V3 In(const V3& p) const { const V3 d = p - o; return { Dot(d, x), Dot(d, y), Dot(d, z) }; }
      V3 Out(const V3& p) const { return o + x * p.x + y * p.y + z * p.z; }
      V3 Turn(const V3& p) const { return x * p.x + y * p.y + z * p.z; }
   };
   Frame Then(const Frame& a, const Frame& b) { return { a.Out(b.o), a.Turn(b.x), a.Turn(b.y), a.Turn(b.z) }; }
   Frame Undo(const Frame& a)
   {
      Frame r;
      r.x = { a.x.x, a.y.x, a.z.x }; r.y = { a.x.y, a.y.y, a.z.y }; r.z = { a.x.z, a.y.z, a.z.z };
      r.o = r.Turn(a.o) * -1;
      return r;
   }

   // ---- the text ------------------------------------------------------------------------------------------------

   struct Val
   {
      enum Kind : unsigned char { None, Num, Str, Enum, Ref, List } kind = None;
      double num = 0;          // Num, or the id of a Ref
      std::string_view text;   // Str, Enum
      unsigned first = 0, count = 0; // List: its values in Doc::vals
   };
   struct Rec { std::string_view type; unsigned first = 0, count = 0; };
   struct Ent { unsigned rec = 0, recs = 0; }; // more than one record: a complex entity, ( A() B() C() )

   struct Doc
   {
      std::vector<Val> vals;
      std::vector<Rec> recs;
      std::unordered_map<int, Ent> ents;
      std::vector<int> order;
      const char *p = nullptr, *end = nullptr;

      void Space()
      {
         for (;;)
         {
            while (p < end && (unsigned char)*p <= ' ')
               p++;
            if (p + 1 < end && p[0] == '/' && p[1] == '*')
            {
               p += 2;
               while (p + 1 < end && !(p[0] == '*' && p[1] == '/'))
                  p++;
               p = std::min(p + 2, end);
               continue;
            }
            return;
         }
      }
      static bool Word(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '!'; }
      std::string_view Name()
      {
         const char* s = p;
         while (p < end && Word(*p))
            p++;
         return { s, (size_t)(p - s) };
      }
      bool Value(Val& v, int depth)
      {
         Space();
         if (p >= end || depth > 64)
            return false;
         const char c = *p;
         if (c == '$' || c == '*') { p++; return true; }
         if (c == '#') { p++; v.kind = Val::Ref; v.num = std::strtol(p, const_cast<char**>(&p), 10); return true; }
         if (c == '\'')
         {
            const char* s = ++p;
            while (p < end && !(*p == '\'' && !(p + 1 < end && p[1] == '\'')))
               p += *p == '\'' ? 2 : 1;
            if (p >= end)
               return false;
            v.kind = Val::Str; v.text = { s, (size_t)(p - s) };
            p++;
            return true;
         }
         if (c == '"')
         {
            for (p++; p < end && *p != '"'; p++) {}
            p = std::min(p + 1, end);
            return true;
         }
         if (c == '.')
         {
            const char* s = ++p;
            while (p < end && *p != '.')
               p++;
            v.kind = Val::Enum; v.text = { s, (size_t)(p - s) };
            p = std::min(p + 1, end);
            return true;
         }
         if (c == '(')
            return Values(v.first, v.count, depth + 1) && (v.kind = Val::List, true);
         if (c == '-' || c == '+' || (c >= '0' && c <= '9'))
         {
            // By hand: strtod follows the machine's language settings and is slow on a file of a million numbers.
            const bool neg = c == '-';
            if (c == '-' || c == '+')
               p++;
            double m = 0;
            int e = 0;
            for (; p < end && *p >= '0' && *p <= '9'; p++) m = m * 10 + (*p - '0');
            if (p < end && *p == '.')
               for (p++; p < end && *p >= '0' && *p <= '9'; p++) { m = m * 10 + (*p - '0'); e--; }
            if (p < end && (*p == 'E' || *p == 'e'))
               e += (int)std::strtol(p + 1, const_cast<char**>(&p), 10);
            v.kind = Val::Num;
            v.num = (e < 0 ? m / std::pow(10.0, -e) : m * std::pow(10.0, e)) * (neg ? -1 : 1);
            return true;
         }
         if (Word(c)) // LENGTH_MEASURE(1.0): the value inside
         {
            Name();
            Space();
            if (p >= end || *p != '(')
               return false;
            unsigned f = 0, n = 0;
            if (!Values(f, n, depth + 1))
               return false;
            if (n > 0)
               v = vals[f];
            return true;
         }
         return false;
      }
      bool Values(unsigned& first, unsigned& count, int depth)
      {
         p++; // the bracket
         std::vector<Val> own;
         for (;;)
         {
            Space();
            if (p >= end)
               return false;
            if (*p == ')') { p++; break; }
            if (*p == ',') { p++; continue; }
            Val v;
            if (!Value(v, depth))
               return false;
            own.push_back(v);
         }
         first = (unsigned)vals.size();
         count = (unsigned)own.size();
         vals.insert(vals.end(), own.begin(), own.end());
         return true;
      }
      bool Record()
      {
         Rec r;
         r.type = Name();
         Space();
         if (r.type.empty() || p >= end || *p != '(' || !Values(r.first, r.count, 0))
            return false;
         recs.push_back(r);
         return true;
      }
      bool Parse(const std::string& text)
      {
         if (text.find("ISO-10303-21") == std::string::npos)
            return false;
         const size_t data = text.find("DATA");
         if (data == std::string::npos)
            return false;
         p = text.data() + data;
         end = text.data() + text.size();
         while (p < end)
         {
            while (p < end && *p != '#') // to the next statement; ENDSEC and a second DATA pass by here too
               p++;
            if (p >= end)
               break;
            const int id = (int)std::strtol(p + 1, const_cast<char**>(&p), 10);
            Space();
            if (p >= end || *p != '=')
               continue;
            p++;
            Space();
            Ent e;
            e.rec = (unsigned)recs.size();
            bool ok = true;
            if (p < end && *p == '(')
            {
               p++;
               for (Space(); p < end && *p != ')'; Space())
                  if (!(ok = Record()))
                     break;
            }
            else
               ok = Record();
            e.recs = (unsigned)recs.size() - e.rec;
            if (ok && e.recs > 0 && ents.emplace(id, e).second)
               order.push_back(id);
            while (p < end && *p != ';')
               p++;
         }
         return !ents.empty();
      }

      const Rec* Get(int id, std::string_view type) const
      {
         const auto it = ents.find(id);
         if (it != ents.end())
            for (unsigned i = 0; i < it->second.recs; i++)
               if (recs[it->second.rec + i].type == type)
                  return &recs[it->second.rec + i];
         return nullptr;
      }
      std::string_view Type(int id) const
      {
         const auto it = ents.find(id);
         return it != ents.end() && it->second.recs == 1 ? recs[it->second.rec].type : std::string_view();
      }
      Val At(const Rec* r, unsigned i) const { return r != nullptr && i < r->count ? vals[r->first + i] : Val(); }
      Val At(const Val& l, unsigned i) const { return l.kind == Val::List && i < l.count ? vals[l.first + i] : Val(); }
      const Rec* First(int id) const
      {
         const auto it = ents.find(id);
         return it != ents.end() ? &recs[it->second.rec] : nullptr;
      }
   };
   int Id(const Val& v) { return v.kind == Val::Ref ? (int)v.num : 0; }
   bool Yes(const Val& v) { return !(v.kind == Val::Enum && v.text == "F"); }

   void PutUtf8(std::string& s, unsigned c)
   {
      if (c < 0x80) s += (char)c;
      else if (c < 0x800) { s += (char)(0xC0 | c >> 6); s += (char)(0x80 | (c & 63)); }
      else if (c < 0x10000) { s += (char)(0xE0 | c >> 12); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
      else { s += (char)(0xF0 | (c >> 18 & 7)); s += (char)(0x80 | (c >> 12 & 63)); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
   }
   std::string Text(const Val& v)
   {
      std::string out;
      if (v.kind != Val::Str)
         return out;
      const std::string_view s = v.text;
      auto hex = [&](size_t at, int n)
      {
         unsigned c = 0;
         for (int k = 0; k < n && at + k < s.size(); k++)
         {
            const char h = s[at + k];
            c = c * 16 + (h >= '0' && h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
         }
         return c;
      };
      for (size_t i = 0; i < s.size(); i++)
      {
         if (s[i] == '\'' && i + 1 < s.size() && s[i + 1] == '\'') { out += '\''; i++; }
         else if (s.compare(i, 4, "\\X2\\") == 0 || s.compare(i, 4, "\\X4\\") == 0)
         {
            const int n = s[i + 2] == '2' ? 4 : 8;
            unsigned high = 0;
            for (i += 4; i + n <= s.size() && s[i] != '\\'; i += n)
            {
               unsigned c = hex(i, n);
               if (c >= 0xD800 && c < 0xDC00) { high = c; continue; }
               if (c >= 0xDC00 && c < 0xE000 && high != 0) { c = 0x10000 + ((high - 0xD800) << 10) + (c - 0xDC00); high = 0; }
               PutUtf8(out, c);
            }
            i += 3; // \X0\ (the loop steps over the last one)
         }
         else if (s.compare(i, 3, "\\X\\") == 0) { PutUtf8(out, hex(i + 3, 2)); i += 4; }
         else if (s.compare(i, 3, "\\S\\") == 0 && i + 3 < s.size()) { PutUtf8(out, 128u + (unsigned char)s[i + 3]); i += 3; }
         else if ((unsigned char)s[i] >= ' ') out += s[i];
      }
      while (!out.empty() && out.back() == ' ')
         out.pop_back();
      return out;
   }

   // ---- curves and surfaces -------------------------------------------------------------------------------------

   // Basis functions and their slopes at t; `span` from FindSpan.
   constexpr int kMaxDegree = 25;
   int FindSpan(const std::vector<double>& k, int deg, int n, double t)
   {
      int s = (int)(std::upper_bound(k.begin() + deg, k.begin() + n + 1, t) - k.begin()) - 1;
      s = std::clamp(s, deg, n - 1);
      while (s > deg && k[s] == k[s + 1])
         s--;
      return s;
   }
   void Basis(const std::vector<double>& k, int deg, int span, double t, double* N, double* D)
   {
      double left[kMaxDegree + 1], right[kMaxDegree + 1], low[kMaxDegree + 1] = { 1 };
      N[0] = 1;
      for (int j = 1; j <= deg; j++)
      {
         if (j == deg)
            std::copy(N, N + deg, low);
         left[j] = t - k[span + 1 - j];
         right[j] = k[span + j] - t;
         double saved = 0;
         for (int r = 0; r < j; r++)
         {
            const double w = right[r + 1] + left[j - r], q = w != 0 ? N[r] / w : 0;
            N[r] = saved + right[r + 1] * q;
            saved = left[j - r] * q;
         }
         N[j] = saved;
      }
      for (int i = 0; i <= deg; i++)
      {
         D[i] = 0;
         if (deg == 0)
            continue;
         const double a = i > 0 ? k[span + i] - k[span - deg + i] : 0;
         const double b = i < deg ? k[span + i + 1] - k[span - deg + i + 1] : 0;
         D[i] = deg * ((a != 0 ? low[i - 1] / a : 0) - (b != 0 ? low[i] / b : 0));
      }
   }

   // The t in [lo, hi] where r(t) is shortest: samples, then Gauss-Newton from the best two.
   template <class F>
   double Nearest(F&& r, double lo, double hi, int samples, bool loop, double hint, bool useHint, double good)
   {
      auto polish = [&](double t)
      {
         const double h = (hi - lo) * 1e-6;
         for (int i = 0; i < 24; i++)
         {
            const V3 a = r(t);
            const double t0 = loop ? t - h : std::max(lo, t - h), t1 = loop ? t + h : std::min(hi, t + h);
            const V3 d = (r(t1) - r(t0)) * (1 / (t1 - t0));
            const double dd = Dot(d, d);
            if (dd < 1e-300)
               break;
            double s = -Dot(a, d) / dd;
            s = std::clamp(s, -(hi - lo) * 0.1, (hi - lo) * 0.1);
            double next = t + s;
            if (loop) { while (next < lo) next += hi - lo; while (next > hi) next -= hi - lo; }
            else next = std::clamp(next, lo, hi);
            const double moved = std::fabs(next - t);
            t = next;
            if (moved < (hi - lo) * 1e-13)
               break;
         }
         return t;
      };
      if (useHint)
      {
         const double t = polish(std::clamp(hint, lo, hi));
         if (Len(r(t)) < good)
            return t;
      }
      std::vector<std::pair<double, int>> d(samples + 1);
      for (int i = 0; i <= samples; i++)
         d[i] = { Len(r(lo + (hi - lo) * i / samples)), i };
      std::partial_sort(d.begin(), d.begin() + 2, d.end());
      const double a = polish(lo + (hi - lo) * d[0].second / samples), b = polish(lo + (hi - lo) * d[1].second / samples);
      return Len(r(a)) <= Len(r(b)) ? a : b;
   }

   struct Curve
   {
      enum Kind { Bad, Line, Circle, Parabola, Hyperbola, Spline, Poly } kind = Bad;
      Frame f;
      double a = 1, b = 1;       // the two radii; a line's direction is f.x and `a` its length
      int deg = 0;
      std::vector<double> knots, w;
      std::vector<V3> pts;
      double lo = 0, hi = 1;     // the whole curve
      bool closed = false;

      V3 At(double t, V3* d = nullptr) const
      {
         switch (kind)
         {
         case Line:
            if (d) *d = f.x * a;
            return f.o + f.x * (a * t);
         case Circle:
            if (d) *d = f.x * (-a * std::sin(t)) + f.y * (b * std::cos(t));
            return f.o + f.x * (a * std::cos(t)) + f.y * (b * std::sin(t));
         case Parabola:
            if (d) *d = f.x * (2 * a * t) + f.y * (2 * a);
            return f.o + f.x * (a * t * t) + f.y * (2 * a * t);
         case Hyperbola:
            if (d) *d = f.x * (a * std::sinh(t)) + f.y * (b * std::cosh(t));
            return f.o + f.x * (a * std::cosh(t)) + f.y * (b * std::sinh(t));
         case Poly:
         {
            const int n = (int)pts.size() - 1;
            const int i = std::clamp((int)std::floor(t), 0, n - 1);
            if (d) *d = pts[i + 1] - pts[i];
            return pts[i] + (pts[i + 1] - pts[i]) * (t - i);
         }
         case Spline:
         {
            if (closed && (t < lo || t > hi))
               t -= std::floor((t - lo) / (hi - lo)) * (hi - lo);
            t = std::clamp(t, lo, hi);
            double N[kMaxDegree + 1], D[kMaxDegree + 1];
            const int s = FindSpan(knots, deg, (int)pts.size(), t);
            Basis(knots, deg, s, t, N, D);
            V3 p, q;
            double wp = 0, wq = 0;
            for (int i = 0; i <= deg; i++)
            {
               const int c = s - deg + i;
               const double g = w.empty() ? 1 : w[c];
               p = p + pts[c] * (N[i] * g); wp += N[i] * g;
               q = q + pts[c] * (D[i] * g); wq += D[i] * g;
            }
            p = p * (1 / wp);
            if (d) *d = (q - p * wq) * (1 / wp);
            return p;
         }
         default: return {};
         }
      }
      double Period() const { return kind == Circle ? kTau : closed ? hi - lo : 0; }
      int Samples() const { return kind == Spline ? std::clamp((int)pts.size() * 4, 32, 2000) : kind == Poly ? (int)pts.size() * 8 : 64; }
      double Find(const V3& p, double good) const
      {
         const V3 q = f.In(p);
         switch (kind)
         {
         case Line: return a != 0 ? q.x / a : 0;
         case Circle: return std::atan2(q.y / b, q.x / a);
         case Parabola: return q.y / (2 * a);
         case Hyperbola: return std::asinh(q.y / b);
         default:
         {
            if (!closed && Len(At(lo) - p) <= good) return lo;
            if (!closed && Len(At(hi) - p) <= good) return hi;
            return Nearest([&](double t) { return At(t) - p; }, lo, hi, Samples(), closed, 0, false, good);
         }
         }
      }
   };

   struct Surface
   {
      enum Kind { Bad, Plane, Cylinder, Cone, Sphere, Torus, Extrude, Revolve, Spline, Offset } kind = Bad;
      Frame f;
      double r = 0, R = 0, slope = 0;  // slope: a cone's tan(half angle)
      std::shared_ptr<Curve> gen;
      V3 dir;
      std::shared_ptr<Surface> base;
      double off = 0;
      int du = 0, dv = 0, nu = 0, nv = 0;
      std::vector<double> ku, kv, w;
      std::vector<V3> pts;
      double per[2] = { 0, 0 };                                  // how far u / v runs before it repeats, 0 = never
      double lo[2] = { -kInf, -kInf }, hi[2] = { kInf, kInf };
      std::vector<double> pole[2];                               // values of u / v where the other one has no meaning
      std::vector<std::array<double, 2>> seeds;                  // splines: where to start looking, with seedPt
      std::vector<V3> seedPt;

      V3 At(double u, double v, V3* pu = nullptr, V3* pv = nullptr) const
      {
         const double c = std::cos(u), s = std::sin(u);
         switch (kind)
         {
         case Plane:
            if (pu) { *pu = f.x; *pv = f.y; }
            return f.o + f.x * u + f.y * v;
         case Cylinder:
         case Cone:
         {
            const double q = r + v * slope;
            if (pu) { *pu = f.x * (-q * s) + f.y * (q * c); *pv = (f.x * c + f.y * s) * slope + f.z; }
            return f.o + f.x * (q * c) + f.y * (q * s) + f.z * v;
         }
         case Sphere:
         case Torus:
         {
            const double cv = std::cos(v), sv = std::sin(v), q = R + r * cv;
            if (pu) { *pu = f.x * (-q * s) + f.y * (q * c); *pv = (f.x * c + f.y * s) * (-r * sv) + f.z * (r * cv); }
            return f.o + f.x * (q * c) + f.y * (q * s) + f.z * (r * sv);
         }
         case Extrude:
         {
            const V3 p = gen->At(u, pu);
            if (pv) *pv = dir;
            return p + dir * v;
         }
         case Revolve:
         {
            V3 d;
            const V3 p = f.In(gen->At(v, pu ? &d : nullptr));
            if (pu)
            {
               const V3 e{ Dot(d, f.x), Dot(d, f.y), Dot(d, f.z) };
               *pu = f.Turn({ -p.x * s - p.y * c, p.x * c - p.y * s, 0 });
               *pv = f.Turn({ e.x * c - e.y * s, e.x * s + e.y * c, e.z });
            }
            return f.Out({ p.x * c - p.y * s, p.x * s + p.y * c, p.z });
         }
         case Offset:
         {
            V3 a, b;
            const V3 p = base->At(u, v, &a, &b);
            if (pu) { *pu = a; *pv = b; }  // near enough: the normal is the base's
            return p + base->Normal(u, v) * off;
         }
         case Spline:
         {
            auto wrap = [&](double t, int k)
            {
               if (per[k] > 0 && (t < lo[k] || t > hi[k]))
                  t -= std::floor((t - lo[k]) / per[k]) * per[k];
               return std::clamp(t, lo[k], hi[k]);
            };
            u = wrap(u, 0); v = wrap(v, 1);
            double Nu[kMaxDegree + 1], Du[kMaxDegree + 1], Nv[kMaxDegree + 1], Dv[kMaxDegree + 1];
            const int su = FindSpan(ku, du, nu, u), sv = FindSpan(kv, dv, nv, v);
            Basis(ku, du, su, u, Nu, Du);
            Basis(kv, dv, sv, v, Nv, Dv);
            V3 p, a, b;
            double wp = 0, wa = 0, wb = 0;
            for (int i = 0; i <= du; i++)
            {
               V3 q, e;
               double wq = 0, we = 0;
               const int row = (su - du + i) * nv + sv - dv;
               for (int j = 0; j <= dv; j++)
               {
                  const double g = w.empty() ? 1 : w[row + j];
                  q = q + pts[row + j] * (Nv[j] * g); wq += Nv[j] * g;
                  e = e + pts[row + j] * (Dv[j] * g); we += Dv[j] * g;
               }
               p = p + q * Nu[i]; wp += wq * Nu[i];
               a = a + q * Du[i]; wa += wq * Du[i];
               b = b + e * Nu[i]; wb += we * Nu[i];
            }
            p = p * (1 / wp);
            if (pu) { *pu = (a - p * wa) * (1 / wp); *pv = (b - p * wb) * (1 / wp); }
            return p;
         }
         default: return {};
         }
      }
      V3 Normal(double u, double v) const
      {
         V3 a, b;
         if (kind == Offset)
            return base->Normal(u, v);
         At(u, v, &a, &b);
         V3 n = Cross(a, b);
         if (Len(n) > 1e-9 * (Dot(a, a) + Dot(b, b)))
            return Unit(n);
         // At a pole one slope is zero: step a little way in.
         double c[2] = { u, v };
         for (int k = 0; k < 2; k++)
         {
            const double span = hi[k] < kInf ? hi[k] - lo[k] : per[k] > 0 ? per[k] : std::max(1.0, std::fabs(r));
            const double h = span * 1e-4;
            c[k] += hi[k] < kInf && c[k] + h > hi[k] ? -h : h;
            if (kind == Cone && k == 1 && r + v * slope <= h)
               c[k] = v + (slope > 0 ? 2 * h : -2 * h);
         }
         At(c[0], c[1], &a, &b);
         return Unit(Cross(a, b));
      }

      void Seed()
      {
         const int a = std::clamp(nu * 3, 12, 160), b = std::clamp(nv * 3, 12, 160);
         for (int i = 0; i <= a; i++)
            for (int j = 0; j <= b; j++)
            {
               const double u = lo[0] + (hi[0] - lo[0]) * i / a, v = lo[1] + (hi[1] - lo[1]) * j / b;
               seeds.push_back({ u, v });
               seedPt.push_back(At(u, v));
            }
      }
      double Newton(const V3& p, double& u, double& v) const
      {
         double best = kInf, bu = u, bv = v;
         for (int i = 0; i < 40; i++)
         {
            V3 a, b;
            const V3 e = At(u, v, &a, &b) - p;
            const double d = Len(e);
            if (d < best) { best = d; bu = u; bv = v; }
            const double A = Dot(a, a), B = Dot(a, b), C = Dot(b, b), g = Dot(a, e), h = Dot(b, e);
            const double k = 1e-9 * (A + C), det = (A + k) * (C + k) - B * B;
            if (det <= 0)
               break;
            double su = -((C + k) * g - B * h) / det, sv = -((A + k) * h - B * g) / det;
            const double U = hi[0] - lo[0], V = hi[1] - lo[1];
            su = std::clamp(su, -U * 0.25, U * 0.25);
            sv = std::clamp(sv, -V * 0.25, V * 0.25);
            double n[2] = { u + su, v + sv };
            for (int m = 0; m < 2; m++)
            {
               if (per[m] > 0) { if (n[m] < lo[m]) n[m] += per[m]; if (n[m] > hi[m]) n[m] -= per[m]; }
               n[m] = std::clamp(n[m], lo[m], hi[m]);
            }
            const double moved = std::fabs(n[0] - u) / U + std::fabs(n[1] - v) / V;
            u = n[0]; v = n[1];
            if (moved < 1e-13)
               break;
         }
         u = bu; v = bv;
         return best;
      }
      // The u, v of a point on the surface; `hint` is the point before it along the edge.
      void Find(const V3& p, double& u, double& v, const double* hint, double good) const
      {
         const V3 q = f.In(p);
         const double ang = std::atan2(q.y, q.x);
         switch (kind)
         {
         case Plane: u = q.x; v = q.y; return;
         case Cylinder:
         case Cone: u = ang; v = q.z; return;
         case Sphere: u = ang; v = std::atan2(q.z, std::hypot(q.x, q.y)); return;
         case Torus: u = ang; v = std::atan2(q.z, std::hypot(q.x, q.y) - R); return;
         case Extrude:
         {
            const V3 n = Unit(dir);
            auto flat = [&](const V3& a) { return a - n * Dot(a, n); };
            u = Nearest([&](double t) { return flat(gen->At(t) - p); }, lo[0], hi[0], gen->Samples(), per[0] > 0,
                        hint ? hint[0] : 0, hint != nullptr, good);
            v = Dot(p - gen->At(u), dir) / Dot(dir, dir);
            return;
         }
         case Revolve:
         {
            const double rad = std::hypot(q.x, q.y);
            auto miss = [&](double t) { const V3 c = f.In(gen->At(t)); return V3{ std::hypot(c.x, c.y) - rad, c.z - q.z, 0 }; };
            v = Nearest(miss, lo[1], hi[1], gen->Samples(), per[1] > 0, hint ? hint[1] : 0, hint != nullptr, good);
            const V3 c = f.In(gen->At(v));
            u = ang - std::atan2(c.y, c.x);
            return;
         }
         case Offset:
         case Spline:
         {
            const Surface& s = kind == Offset ? *base : *this;
            if (hint != nullptr)
            {
               u = hint[0]; v = hint[1];
               if (Newton(p, u, v) < good)
                  return;
            }
            if (s.seeds.empty()) { u = v = 0; return; }
            int at[4] = { -1, -1, -1, -1 };
            double d[4] = { kInf, kInf, kInf, kInf };
            for (int i = 0; i < (int)s.seeds.size(); i++)
            {
               double e = Len(s.seedPt[i] - p);
               int k = i;
               for (int j = 0; j < 4; j++)
                  if (e < d[j]) { std::swap(e, d[j]); std::swap(k, at[j]); }
            }
            double best = kInf;
            for (int j : at)
            {
               double a = s.seeds[std::max(j, 0)][0], b = s.seeds[std::max(j, 0)][1];
               const double e = Newton(p, a, b);
               if (e < best) { best = e; u = a; v = b; }
               if (best < good)
                  break;
            }
            return;
         }
         default: u = v = 0;
         }
      }
   };

   // ---- the model -----------------------------------------------------------------------------------------------

   struct Mesh1
   {
      std::vector<V3> p, n;
      std::vector<std::array<float, 2>> uv;
      std::vector<unsigned> idx;
      bool ok = false;
   };
   struct Units { double mm = 1, rad = 1; std::string name = "mm"; };

   struct Reader
   {
      Doc d;
      double size = 1;         // the longest side of everything, in file units
      double eps = 1e-7;       // points closer than this are one
      double chord = 0, turn = 0.2;
      std::unordered_map<int, Mesh1> faces;            // by ADVANCED_FACE
      std::unordered_map<int, std::vector<V3>> edges;  // by EDGE_CURVE, from its first vertex to its second
      std::unordered_map<int, double> faceRad;
      std::unordered_map<int, std::vector<std::pair<int, bool>>> uses; // EDGE_CURVE -> the faces beside it, and which way each runs

      V3 Triple(int id) const
      {
         const Rec* r = d.First(id);
         const Val l = d.At(r, 1);
         return { d.At(l, 0).num, d.At(l, 1).num, d.At(l, 2).num };
      }
      V3 Vertex(int id) const { return Triple(Id(d.At(d.Get(id, "VERTEX_POINT"), 1))); }
      Frame Axis(int id) const
      {
         Frame f;
         const Rec* r = d.First(id);
         if (r == nullptr)
            return f;
         f.o = Triple(Id(d.At(r, 1)));
         if (const int z = Id(d.At(r, 2)))
            f.z = Unit(Triple(z));
         V3 x = std::fabs(f.z.x) < 0.9 ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 };
         if (r->type != "AXIS1_PLACEMENT")
            if (const int a = Id(d.At(r, 3)))
            {
               const V3 given = Triple(a);
               if (Len(Cross(given, f.z)) > 1e-9 * Len(given))
                  x = given;
            }
         f.x = Unit(x - f.z * Dot(x, f.z));
         f.y = Cross(f.z, f.x);
         return f;
      }

      // Knots: given with multiplicities, or made up for the uniform and Bezier forms.
      std::vector<double> Knots(int id, const Rec* withKnots, unsigned mult, unsigned at, int deg, int n) const
      {
         std::vector<double> k;
         if (withKnots != nullptr)
         {
            const Val m = d.At(withKnots, mult), v = d.At(withKnots, at);
            for (unsigned i = 0; i < v.count; i++)
               k.insert(k.end(), (size_t)std::clamp(d.At(m, i).num, 0.0, 1000.0), d.At(v, i).num);
         }
         else
         {
            const bool uniform = d.Get(id, "UNIFORM_CURVE") || d.Get(id, "UNIFORM_SURFACE");
            const bool bezier = d.Get(id, "BEZIER_CURVE") || d.Get(id, "BEZIER_SURFACE");
            for (int i = 0; i < n + deg + 1; i++)
               k.push_back(uniform ? i - deg : bezier ? std::clamp((i + deg - 1) / deg - 1, 0, (n - 1) / deg)
                                             : std::clamp(i - deg, 0, n - deg));
         }
         return (int)k.size() == n + deg + 1 && std::is_sorted(k.begin(), k.end()) && k[deg] < k[n] ? k : std::vector<double>();
      }

      std::shared_ptr<Curve> ReadCurve(int id, double rad, int depth = 0) const
      {
         auto c = std::make_shared<Curve>();
         const auto it = d.ents.find(id);
         if (it == d.ents.end() || depth > 8)
            return c;
         const Rec* r = d.First(id);
         const std::string_view t = it->second.recs == 1 ? r->type : std::string_view();
         if (t == "SURFACE_CURVE" || t == "SEAM_CURVE" || t == "INTERSECTION_CURVE")
            return ReadCurve(Id(d.At(r, 1)), rad, depth + 1);
         if (t == "TRIMMED_CURVE") // the edge's own ends cut it
            return ReadCurve(Id(d.At(r, 1)), rad, depth + 1);
         if (t == "LINE")
         {
            c->f.o = Triple(Id(d.At(r, 1)));
            const Rec* v = d.Get(Id(d.At(r, 2)), "VECTOR");
            c->f.x = Unit(Triple(Id(d.At(v, 1))), { 1, 0, 0 });
            c->a = 1;
            c->lo = -2 * size - Len(c->f.o); c->hi = -c->lo;
            c->kind = Curve::Line;
         }
         else if (t == "CIRCLE" || t == "ELLIPSE" || t == "HYPERBOLA" || t == "PARABOLA")
         {
            c->f = Axis(Id(d.At(r, 1)));
            c->a = d.At(r, 2).num;
            c->b = t == "CIRCLE" || t == "PARABOLA" ? c->a : d.At(r, 3).num;
            if (c->a == 0 || c->b == 0)
               return c;
            c->kind = t == "HYPERBOLA" ? Curve::Hyperbola : t == "PARABOLA" ? Curve::Parabola : Curve::Circle;
            c->lo = c->kind == Curve::Circle ? 0 : -8; c->hi = c->kind == Curve::Circle ? kTau : 8;
         }
         else if (t == "POLYLINE")
         {
            const Val l = d.At(r, 1);
            for (unsigned i = 0; i < l.count; i++)
               c->pts.push_back(Triple(Id(d.At(l, i))));
            if (c->pts.size() < 2)
               return c;
            c->hi = (double)c->pts.size() - 1;
            c->kind = Curve::Poly;
         }
         else
         {
            const Rec* k = d.Get(id, "B_SPLINE_CURVE_WITH_KNOTS");
            const Rec* s = d.Get(id, "B_SPLINE_CURVE");
            const bool one = s == nullptr; // one record holds everything, after its name
            if (one)
               s = k != nullptr ? k : d.First(id);
            if (s == nullptr || (one && k == nullptr && t != "QUASI_UNIFORM_CURVE" && t != "UNIFORM_CURVE" && t != "BEZIER_CURVE"))
               return c;
            c->deg = (int)d.At(s, one ? 1 : 0).num;
            const Val l = d.At(s, one ? 2 : 1);
            for (unsigned i = 0; i < l.count; i++)
               c->pts.push_back(Triple(Id(d.At(l, i))));
            const int n = (int)c->pts.size();
            if (c->deg < 1 || c->deg > kMaxDegree || n <= c->deg)
               return c;
            c->knots = Knots(id, k, one ? 6 : 0, one ? 7 : 1, c->deg, n);
            if (c->knots.empty())
               return c;
            if (const Rec* q = d.Get(id, "RATIONAL_B_SPLINE_CURVE"))
            {
               const Val w = d.At(q, 0);
               if ((int)w.count != n)
                  return c;
               for (int i = 0; i < n; i++)
                  c->w.push_back(d.At(w, i).num);
            }
            c->lo = c->knots[c->deg]; c->hi = c->knots[n];
            c->kind = Curve::Spline;
            c->closed = Len(c->At(c->lo) - c->At(c->hi)) < eps;
         }
         return c;
      }

      std::shared_ptr<Surface> ReadSurface(int id, double rad, int depth = 0) const
      {
         auto s = std::make_shared<Surface>();
         const auto it = d.ents.find(id);
         if (it == d.ents.end() || depth > 8)
            return s;
         const Rec* r = d.First(id);
         const std::string_view t = it->second.recs == 1 ? r->type : std::string_view();
         auto turnsU = [&] { s->per[0] = kTau; };
         if (t == "PLANE") { s->f = Axis(Id(d.At(r, 1))); s->kind = Surface::Plane; }
         else if (t == "CYLINDRICAL_SURFACE" || t == "CONICAL_SURFACE")
         {
            s->f = Axis(Id(d.At(r, 1)));
            s->r = d.At(r, 2).num;
            s->slope = t[1] == 'O' ? std::tan(d.At(r, 3).num * rad) : 0;
            s->kind = s->slope != 0 ? Surface::Cone : Surface::Cylinder;
            if (s->slope != 0)
               s->pole[1] = { -s->r / s->slope };
            turnsU();
         }
         else if (t == "SPHERICAL_SURFACE")
         {
            s->f = Axis(Id(d.At(r, 1)));
            s->r = d.At(r, 2).num;
            s->lo[1] = -kPi / 2; s->hi[1] = kPi / 2;
            s->pole[1] = { -kPi / 2, kPi / 2 };
            s->kind = Surface::Sphere;
            turnsU();
         }
         else if (t == "TOROIDAL_SURFACE" || t == "DEGENERATE_TOROIDAL_SURFACE")
         {
            s->f = Axis(Id(d.At(r, 1)));
            s->R = d.At(r, 2).num; s->r = d.At(r, 3).num;
            s->per[1] = kTau;
            s->kind = Surface::Torus;
            turnsU();
         }
         else if (t == "SURFACE_OF_LINEAR_EXTRUSION")
         {
            s->gen = ReadCurve(Id(d.At(r, 1)), rad);
            const Rec* v = d.Get(Id(d.At(r, 2)), "VECTOR");
            s->dir = Unit(Triple(Id(d.At(v, 1))));
            if (s->gen->kind == Curve::Bad)
               return s;
            s->lo[0] = s->gen->lo; s->hi[0] = s->gen->hi;
            s->per[0] = s->gen->Period();
            s->kind = Surface::Extrude;
         }
         else if (t == "SURFACE_OF_REVOLUTION")
         {
            s->gen = ReadCurve(Id(d.At(r, 1)), rad);
            s->f = Axis(Id(d.At(r, 2)));
            if (s->gen->kind == Curve::Bad)
               return s;
            s->lo[1] = s->gen->lo; s->hi[1] = s->gen->hi;
            s->per[1] = s->gen->Period();
            for (const double v : { s->lo[1], s->hi[1] })
            {
               const V3 q = s->f.In(s->gen->At(v));
               if (s->per[1] == 0 && std::hypot(q.x, q.y) < eps * 10)
                  s->pole[1].push_back(v);
            }
            if (s->gen->kind == Curve::Line) // where the line meets the axis
            {
               const V3 q = s->f.In(s->gen->f.o), e{ Dot(s->gen->f.x, s->f.x), Dot(s->gen->f.x, s->f.y), 0 };
               const double ee = Dot(e, e), v = ee > 1e-18 ? -(q.x * e.x + q.y * e.y) / ee : 0;
               const V3 m = s->f.In(s->gen->At(v));
               if (ee > 1e-18 && std::hypot(m.x, m.y) < eps * 10)
                  s->pole[1] = { v };
            }
            if (s->gen->kind == Curve::Circle) // an arc through the axis: the sphere's two ends
               for (int i = 0; i < 720; i++)
               {
                  auto side = [&](double v) { V3 e; const V3 q = s->f.In(s->gen->At(v, &e)); return q.x * Dot(e, s->f.x) + q.y * Dot(e, s->f.y); };
                  double a = kTau * i / 720 - 1e-3, b = a + kTau / 720;
                  if (!(side(a) < 0 && side(b) >= 0))
                     continue;
                  for (int k = 0; k < 60; k++) { const double m = (a + b) / 2; (side(m) < 0 ? a : b) = m; }
                  const V3 q = s->f.In(s->gen->At(a));
                  if (std::hypot(q.x, q.y) < eps * 10)
                     s->pole[1].push_back(a);
               }
            s->kind = Surface::Revolve;
            turnsU();
         }
         else if (t == "RECTANGULAR_TRIMMED_SURFACE" || t == "CURVE_BOUNDED_SURFACE")
            return ReadSurface(Id(d.At(r, 1)), rad, depth + 1);
         else if (t == "OFFSET_SURFACE")
         {
            s->base = ReadSurface(Id(d.At(r, 1)), rad, depth + 1);
            s->off = d.At(r, 2).num;
            if (s->base->kind == Surface::Bad)
               return s;
            const Surface& b = *s->base;
            for (int k = 0; k < 2; k++)
            {
               s->per[k] = b.per[k]; s->lo[k] = b.lo[k]; s->hi[k] = b.hi[k]; s->pole[k] = b.pole[k];
               if (s->lo[k] <= -kInf) { s->lo[k] = -2 * size; s->hi[k] = 2 * size; }
               if (b.per[k] > 0 && b.kind != Surface::Spline) { s->lo[k] = 0; s->hi[k] = b.per[k]; }
            }
            s->kind = Surface::Offset;
            if (b.seeds.empty()) // the base has none of its own when it is a plain shape
            {
               auto c = std::make_shared<Surface>(b);
               for (int i = 0; i <= 32; i++)
                  for (int j = 0; j <= 32; j++)
                  {
                     const double u = s->lo[0] + (s->hi[0] - s->lo[0]) * i / 32, v = s->lo[1] + (s->hi[1] - s->lo[1]) * j / 32;
                     c->seeds.push_back({ u, v });
                     c->seedPt.push_back(s->At(u, v));
                  }
               s->base = c;
            }
         }
         else
         {
            const Rec* k = d.Get(id, "B_SPLINE_SURFACE_WITH_KNOTS");
            const Rec* b = d.Get(id, "B_SPLINE_SURFACE");
            const bool one = b == nullptr;
            if (one)
               b = k != nullptr ? k : d.First(id);
            if (b == nullptr || (one && k == nullptr && t != "QUASI_UNIFORM_SURFACE" && t != "UNIFORM_SURFACE" && t != "BEZIER_SURFACE"))
               return s;
            const unsigned at = one ? 1 : 0;
            s->du = (int)d.At(b, at).num; s->dv = (int)d.At(b, at + 1).num;
            const Val rows = d.At(b, at + 2);
            s->nu = (int)rows.count; s->nv = (int)d.At(rows, 0).count;
            for (int i = 0; i < s->nu; i++)
            {
               const Val row = d.At(rows, i);
               if ((int)row.count != s->nv)
                  return s;
               for (int j = 0; j < s->nv; j++)
                  s->pts.push_back(Triple(Id(d.At(row, j))));
            }
            if (s->du < 1 || s->dv < 1 || s->du > kMaxDegree || s->dv > kMaxDegree || s->nu <= s->du || s->nv <= s->dv)
               return s;
            s->ku = Knots(id, k, one ? 8 : 0, one ? 10 : 2, s->du, s->nu);
            s->kv = Knots(id, k, one ? 9 : 1, one ? 11 : 3, s->dv, s->nv);
            if (s->ku.empty() || s->kv.empty())
               return s;
            if (const Rec* q = d.Get(id, "RATIONAL_B_SPLINE_SURFACE"))
            {
               const Val w = d.At(q, 0);
               for (unsigned i = 0; i < w.count; i++)
                  for (unsigned j = 0; j < d.At(w, i).count; j++)
                     s->w.push_back(d.At(d.At(w, i), j).num);
               if (s->w.size() != s->pts.size())
                  return s;
            }
            s->lo[0] = s->ku[s->du]; s->hi[0] = s->ku[s->nu];
            s->lo[1] = s->kv[s->dv]; s->hi[1] = s->kv[s->nv];
            s->kind = Surface::Spline;
            // Closed on itself, or a side pulled together to a point?
            for (int m = 0; m < 2; m++)
            {
               auto at2 = [&](double a, double o) { return m == 0 ? s->At(a, o) : s->At(o, a); };
               const int n = 1 - m;
               bool closed = true, p0 = true, p1 = true;
               const V3 a0 = at2(s->lo[m], s->lo[n]), a1 = at2(s->hi[m], s->lo[n]);
               for (int i = 0; i <= 16; i++)
               {
                  const double o = s->lo[n] + (s->hi[n] - s->lo[n]) * i / 16;
                  const V3 a = at2(s->lo[m], o), b2 = at2(s->hi[m], o);
                  closed = closed && Len(a - b2) < eps;
                  p0 = p0 && Len(a - a0) < eps;
                  p1 = p1 && Len(b2 - a1) < eps;
               }
               if (closed && !(p0 && p1)) s->per[m] = s->hi[m] - s->lo[m];
               if (p0) s->pole[m].push_back(s->lo[m]);
               if (p1) s->pole[m].push_back(s->hi[m]);
            }
            s->Seed();
         }
         return s;
      }

      std::vector<V3> CutEdge(int id, double rad) const
      {
         std::vector<V3> out;
         const Rec* r = d.Get(id, "EDGE_CURVE");
         if (r == nullptr)
            return out;
         const int va = Id(d.At(r, 1)), vb = Id(d.At(r, 2));
         const V3 a = Vertex(va), b = Vertex(vb);
         const auto c = ReadCurve(Id(d.At(r, 3)), rad);
         const bool same = Yes(d.At(r, 4)), ring = va == vb || Len(a - b) < eps;
         if (c->kind == Curve::Bad || c->kind == Curve::Line)
            return { a, b };
         const double good = std::max(eps, size * 1e-6);
         double t0 = c->Find(a, good), t1 = c->Find(b, good);
         const double P = c->Period();
         if (P > 0)
         {
            const double tiny = P * 1e-9;
            if (ring) t1 = t0 + (same ? P : -P);
            else if (same) { while (t1 <= t0 + tiny) t1 += P; while (t1 > t0 + P + tiny) t1 -= P; }
            else { while (t1 >= t0 - tiny) t1 -= P; while (t1 < t0 - P - tiny) t1 += P; }
         }
         else if (ring) { t0 = same ? c->lo : c->hi; t1 = same ? c->hi : c->lo; }
         // Start from pieces no longer than the curve's own (knots, a sixth of a turn), then halve what bends too much.
         std::vector<double> ts = { t0 };
         const double lo = std::min(t0, t1), hi = std::max(t0, t1);
         if (c->kind == Curve::Spline)
         {
            for (const double k : c->knots)
               for (int s = P > 0 ? -1 : 0; s <= (P > 0 ? 1 : 0); s++)
                  if (k + s * P > lo + (hi - lo) * 1e-6 && k + s * P < hi - (hi - lo) * 1e-6)
                     ts.push_back(k + s * P);
         }
         else if (c->kind == Curve::Poly)
            for (double k = std::floor(lo) + 1; k < hi - 1e-9; k++)
               ts.push_back(k);
         else
         {
            const int n = c->kind == Curve::Circle ? std::max(2, (int)std::ceil((hi - lo) / turn - 1e-6)) : 4;
            for (int i = 1; i < n; i++)
               ts.push_back(t0 + (t1 - t0) * i / n);
         }
         ts.push_back(t1);
         std::sort(ts.begin(), ts.end());
         ts.erase(std::unique(ts.begin(), ts.end()), ts.end());
         if (c->kind == Curve::Spline) // a wave can cross its own chord at the middle: look at halves
            for (size_t i = 0, n = ts.size(); i + 1 < n; i++)
               ts.push_back((ts[i] + ts[i + 1]) / 2);
         std::sort(ts.begin(), ts.end());
         if (t1 < t0)
            std::reverse(ts.begin(), ts.end());
         std::function<void(double, const V3&, const V3&, double, const V3&, const V3&, int)> split =
            [&](double s, const V3& p, const V3& dp, double e, const V3& q, const V3& dq, int depth)
         {
            if (depth < 12)
            {
               const double m = (s + e) / 2;
               V3 dm;
               const V3 pm = c->At(m, &dm);
               const double bend = Len(pm - (p + q) * 0.5), cosA = Dot(Unit(dp), Unit(dq)), wide = Len(q - p);
               // An S-shaped piece hides from the middle: its slope there tells.
               const double cosB = Dot(Unit(dp), Unit(dm));
               if ((bend > chord || std::min(cosA, cosB) < std::cos(turn * 1.05)) && std::max(wide, bend) > eps * 4)
               {
                  split(s, p, dp, m, pm, dm, depth + 1);
                  out.push_back(pm);
                  split(m, pm, dm, e, q, dq, depth + 1);
               }
            }
         };
         out.push_back(a);
         for (size_t i = 0; i + 1 < ts.size(); i++)
         {
            V3 dp, dq;
            const V3 p = c->At(ts[i], &dp), q = c->At(ts[i + 1], &dq);
            if (c->kind != Curve::Poly)
               split(ts[i], p, dp, ts[i + 1], q, dq, 0);
            out.push_back(i + 2 == ts.size() ? b : q);
         }
         return out;
      }

      struct BP { double c[2]; V3 p; int pole = 0; }; // pole: 1 + the axis whose value is lost here
      struct Loop { std::vector<BP> pts; int wind[2] = { 0, 0 }; bool onlyPole = false, seam = false; }; // seam: runs along one edge twice, or through a pole

      // Some writers get a bound's direction wrong. The face on the other side of an edge must run it the other way,
      // so the neighbours vote.
      bool Direction(int face, int loopId, bool forward) const
      {
         const Val l = d.At(d.Get(loopId, "EDGE_LOOP"), 1);
         int votes = 0;
         for (unsigned i = 0; i < l.count; i++)
         {
            const Rec* o = d.Get(Id(d.At(l, i)), "ORIENTED_EDGE");
            const auto u = uses.find(Id(d.At(o, 3)));
            if (u == uses.end() || u->second.size() != 2 || u->second[0].first == u->second[1].first)
               continue;
            const bool other = u->second[u->second[0].first == face ? 1 : 0].second;
            votes += (Yes(d.At(o, 4)) == forward) != other ? 1 : -1;
         }
         return votes < 0 ? !forward : forward;
      }

      Loop Bound(const Surface& s, int loopId, bool forward, double good, double sense) const
      {
         Loop L;
         if (d.Get(loopId, "VERTEX_LOOP") != nullptr) { L.onlyPole = true; return L; }
         std::vector<V3> p3;
         if (const Rec* poly = d.Get(loopId, "POLY_LOOP"))
         {
            const Val l = d.At(poly, 1);
            for (unsigned i = 0; i < l.count; i++)
               p3.push_back(Triple(Id(d.At(l, i))));
         }
         const Val l = d.At(d.Get(loopId, "EDGE_LOOP"), 1);
         std::set<int> once;
         for (unsigned i = 0; i < l.count; i++)
         {
            const Rec* o = d.Get(Id(d.At(l, i)), "ORIENTED_EDGE");
            L.seam = !once.insert(Id(d.At(o, 3))).second || L.seam;
            const auto e = edges.find(Id(d.At(o, 3)));
            if (e == edges.end() || e->second.empty())
               continue;
            const std::vector<V3>& q = e->second;
            const bool fwd = Yes(d.At(o, 4));
            for (size_t k = 0; k + 1 < q.size(); k++)
               p3.push_back(fwd ? q[k] : q[q.size() - 1 - k]);
         }
         if (!forward)
            std::reverse(p3.begin(), p3.end());
         const double* hint = nullptr;
         double last[2] = { 0, 0 };
         for (const V3& p : p3)
         {
            if (!L.pts.empty() && Len(L.pts.back().p - p) < eps * 0.01)
               continue;
            BP b;
            b.p = p;
            s.Find(p, b.c[0], b.c[1], hint, good);
            for (int m = 0; m < 2; m++)
               for (const double q : s.pole[m])
               {
                  // The surface's own point there, whatever the other value: is this it?
                  double c[2];
                  c[m] = q; c[1 - m] = s.lo[1 - m] > -kInf ? s.lo[1 - m] : 0;
                  if (Len(s.At(c[0], c[1]) - p) < std::max(eps * 10, size * 1e-6)) { b.pole = 1 + (1 - m); b.c[m] = q; L.seam = true; }
               }
            if (b.pole == 0) { last[0] = b.c[0]; last[1] = b.c[1]; hint = last; }
            L.pts.push_back(b);
         }
         if (L.pts.size() > 1 && Len(L.pts.back().p - L.pts.front().p) < eps * 0.01)
            L.pts.pop_back();
         const int n = (int)L.pts.size();
         // Follow the loop round: each point next to the one before it, over the place where u starts again.
         for (int m = 0; m < 2; m++)
         {
            const double P = s.per[m];
            int first = -1, prev = -1, pole = -1;
            for (int i = 0; i < n; i++)
            {
               BP& b = L.pts[i];
               if (b.pole == 1 + m) { pole = i; continue; }
               if (P > 0 && prev >= 0)
                  b.c[m] -= std::round((b.c[m] - L.pts[prev].c[m]) / P) * P;
               if (first < 0) first = i;
               prev = i;
            }
            if (first < 0)
               continue;
            if (P > 0)
            {
               const int k = (int)std::lround((L.pts[prev].c[m] - L.pts[first].c[m]) / P);
               L.wind[m] = k;
               if (k != 0 && pole >= 0)
               {
                  for (int i = pole + 1; i < n; i++)
                     L.pts[i].c[m] -= k * P;
                  L.wind[m] = 0;
               }
            }
         }
         // Through both poles of a ball, the two halves of the loop may lie a whole turn apart: the way it runs says
         // which side is the face.
         if (s.per[0] > 0 && s.pole[1].size() >= 2)
         {
            int p0 = -1, p1 = -1;
            for (int i = 0; i < n; i++)
               if (L.pts[i].pole == 1)
               {
                  if (p0 < 0) p0 = i;
                  else if (p1 < 0 && L.pts[i].c[1] != L.pts[p0].c[1]) p1 = i;
               }
            if (p1 >= 0)
            {
               double best = -kInf;
               int turn1 = 0;
               for (const int k : { 0, 1, -1 })
               {
                  // Twice the area with the poles as whole rows: each half adds the ground left of it.
                  double a = 0;
                  std::vector<BP> q;
                  for (int i = 0; i < n; i++)
                  {
                     BP b = L.pts[i];
                     if (b.pole == 1)
                     {
                        BP one = b, two = b;
                        one.c[0] = L.pts[(i + n - 1) % n].c[0] + (i > p0 && i <= p1 ? k * s.per[0] : 0);
                        two.c[0] = L.pts[(i + 1) % n].c[0] + (i >= p0 && i < p1 ? k * s.per[0] : 0);
                        q.push_back(one); q.push_back(two);
                        continue;
                     }
                     if (i > p0 && i < p1) b.c[0] += k * s.per[0];
                     q.push_back(b);
                  }
                  a = Area(q) * sense;
                  // The right one runs the right way round and covers no more than the ball.
                  const double most = s.per[0] * (s.pole[1][1] - s.pole[1][0]) * 1.0001;
                  if (a <= 0 || a > most) a = -std::fabs(a) - most;
                  if (a > best) { best = a; turn1 = k; }
               }
               for (int i = p0 + 1; i < p1; i++)
                  L.pts[i].c[0] += turn1 * s.per[0];
            }
         }
         // A pole takes the value of the point before it, then of the point after.
         std::vector<BP> open;
         for (int i = 0; i < n; i++)
         {
            const BP& b = L.pts[i];
            if (b.pole == 0) { open.push_back(b); continue; }
            const int m = b.pole - 1;
            int a = (i + n - 1) % n, z = (i + 1) % n;
            while (L.pts[a].pole == b.pole && a != i) a = (a + n - 1) % n;
            while (L.pts[z].pole == b.pole && z != i) z = (z + 1) % n;
            BP one = b, two = b;
            one.c[m] = L.pts[a].c[m]; two.c[m] = L.pts[z].c[m];
            open.push_back(one);
            if (one.c[m] != two.c[m])
               open.push_back(two);
         }
         L.pts.swap(open);
         return L;
      }

      static double Area(const std::vector<BP>& p)
      {
         double a = 0;
         for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
            a += (p[j].c[0] - p[i].c[0]) * (p[j].c[1] + p[i].c[1]) / 2;
         return a;
      }
      static bool Inside(const std::vector<BP>& p, double x, double y)
      {
         bool in = false;
         for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
            if ((p[i].c[1] > y) != (p[j].c[1] > y) &&
                x < (p[j].c[0] - p[i].c[0]) * (y - p[i].c[1]) / (p[j].c[1] - p[i].c[1]) + p[i].c[0])
               in = !in;
         return in;
      }
      static bool Cross2(const double* a, const double* b, const double* c, const double* e, double shiftAxis, int axis)
      {
         double C[2] = { c[0], c[1] }, E[2] = { e[0], e[1] };
         C[axis] += shiftAxis; E[axis] += shiftAxis;
         auto side = [](const double* p, const double* q, const double* r) { return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]); };
         const double s1 = side(a, b, C), s2 = side(a, b, E), s3 = side(C, E, a), s4 = side(C, E, b);
         return ((s1 > 0) != (s2 > 0)) && ((s3 > 0) != (s4 > 0));
      }

      // How far u and v may step before the surface leaves its chord by `chord`, or turns by `turn`.
      void Steps(const Surface& s, const double* lo, const double* hi, double* step) const
      {
         for (int m = 0; m < 2; m++)
         {
            const double range = hi[m] - lo[m];
            step[m] = range;
            if (range <= 0 || s.kind == Surface::Plane || ((s.kind == Surface::Cylinder || s.kind == Surface::Cone) && m == 1))
               continue;
            const int cells = s.kind == Surface::Spline ? (m == 0 ? s.nu : s.nv) * 2 : 16;
            const int n = std::clamp(cells, 12, 96);
            const double w = range / n, o = 1 - m;
            for (int k = 0; k <= 8; k++)
            {
               const double other = lo[(int)o] + (hi[(int)o] - lo[(int)o]) * k / 8;
               auto at = [&](double t) { return m == 0 ? s.At(t, other) : s.At(other, t); };
               V3 p = at(lo[m]), dir;
               for (int i = 0; i < n; i++)
               {
                  const V3 q = at(lo[m] + w * (i + 1)), mid = at(lo[m] + w * (i + 0.5));
                  const double sag = Len(mid - (p + q) * 0.5), wide = Len(q - p);
                  if (wide > eps)
                  {
                     const double bend = std::acos(std::clamp(Dot(Unit(mid - p), Unit(q - mid)), -1.0, 1.0)) * 2;
                     step[m] = std::min(step[m], w * std::sqrt(chord / std::max(sag, 1e-300)));
                     if (wide > chord)
                        step[m] = std::min(step[m], w * turn / std::max(bend, 1e-12));
                  }
                  p = q;
               }
            }
            step[m] = std::max(step[m], range / 256);
         }
      }

      Mesh1 CutFace(int id, double rad) const
      {
         Mesh1 out;
         const Rec* r = d.Get(id, "ADVANCED_FACE");
         if (r == nullptr)
            r = d.Get(id, "FACE_SURFACE");
         const auto sp = ReadSurface(Id(d.At(r, 2)), rad);
         const Surface& s = *sp;
         if (s.kind == Surface::Bad)
            return out;
         const bool same = Yes(d.At(r, 3));
         const double good = std::max(eps * 10, size * 1e-6);
         std::vector<Loop> loops, winding;
         const Val bounds = d.At(r, 1);
         for (unsigned i = 0; i < bounds.count; i++)
         {
            const Rec* b = d.First(Id(d.At(bounds, i)));
            const int loop = Id(d.At(b, 1));
            Loop L = Bound(s, loop, Direction(id, loop, Yes(d.At(b, 2))), good, same ? 1 : -1);
            if (L.onlyPole || L.pts.size() < 2)
               continue;
            (L.wind[0] != 0 || L.wind[1] != 0 ? winding : loops).push_back(std::move(L));
         }

         // The box of the bounds in u, v, for the steps; the whole surface when nothing bounds a side.
         double lo[2] = { kInf, kInf }, hi[2] = { -kInf, -kInf };
         for (const auto* set : { &loops, &winding })
            for (const Loop& L : *set)
               for (const BP& b : L.pts)
                  for (int m = 0; m < 2; m++) { lo[m] = std::min(lo[m], b.c[m]); hi[m] = std::max(hi[m], b.c[m]); }
         auto whole = [&](int m) { return s.lo[m] > -kInf && s.kind != Surface::Extrude ? std::array<double, 2>{ s.lo[m], s.hi[m] }
                                       : s.per[m] > 0 ? std::array<double, 2>{ 0.0, s.per[m] } : std::array<double, 2>{ lo[m], hi[m] }; };
         const double sense = same ? 1 : -1;
         bool outer = false;
         for (const Loop& L : loops)
            outer = outer || L.seam || Area(L.pts) * sense > 0; // a file may have the turn wrong; a seam is never a hole
         const bool closedShape = s.per[0] > 0 && (s.per[1] > 0 || s.pole[1].size() >= 2);
         const bool full = winding.empty() && (loops.empty() || (!outer && closedShape));
         if (full && !closedShape && s.kind != Surface::Spline)
            return out;
         if (full || !winding.empty())
            for (int m = 0; m < 2; m++)
            {
               const auto w = whole(m);
               if (w[0] > -kInf && w[1] < kInf && w[1] > w[0] && (full || s.pole[m].size() + (s.per[m] > 0) > 0) && s.kind != Surface::Cone)
               { lo[m] = std::min(lo[m], w[0]); hi[m] = std::max(hi[m], w[1]); }
            }
         if (s.kind == Surface::Cone && winding.size() == 1)
         { lo[1] = std::min(lo[1], s.pole[1][0]); hi[1] = std::max(hi[1], s.pole[1][0]); }
         double step[2];
         Steps(s, lo, hi, step);
         for (double& q : step)
            if (!(q > 0))
               q = 1;

         // A straight run between two uv points, without its ends' twin; the points are the surface's.
         auto run = [&](std::vector<BP>& to, const BP& a, const BP& b, bool withEnds)
         {
            const double n0 = std::fabs(b.c[0] - a.c[0]) / step[0], n1 = std::fabs(b.c[1] - a.c[1]) / step[1];
            const int n = std::clamp((int)std::ceil(std::max(n0, n1) - 1e-6), 1, 512);
            if (withEnds) to.push_back(a);
            for (int i = 1; i < n; i++)
            {
               BP q;
               for (int m = 0; m < 2; m++) q.c[m] = a.c[m] + (b.c[m] - a.c[m]) * i / n;
               q.p = s.At(q.c[0], q.c[1]);
               to.push_back(q);
            }
            if (withEnds) to.push_back(b);
         };

         std::vector<std::vector<BP>> polys;
         if (full)
         {
            // The whole surface, cut open where no hole is in the way.
            const auto U = whole(0), V = whole(1);
            double best = 0;
            if (s.per[0] > 0)
               for (int t = 0; t < 32; t++)
               {
                  const double cut = s.per[0] * t / 32;
                  bool clear = true;
                  for (const Loop& L : loops)
                     for (const BP& b : L.pts)
                     {
                        double q = b.c[0] - (U[0] + cut);
                        q -= std::round(q / s.per[0]) * s.per[0];
                        clear = clear && std::fabs(q) > s.per[0] / 48;
                     }
                  if (clear) { best = cut; break; }
               }
            BP c[4];
            for (int i = 0; i < 4; i++)
            {
               c[i].c[0] = (i == 1 || i == 2 ? U[1] : U[0]) + best;
               c[i].c[1] = i >= 2 ? V[1] : V[0];
               c[i].p = s.At(c[i].c[0], c[i].c[1]);
            }
            std::vector<BP> p, side;
            run(side, c[0], c[3], true);
            p.push_back(c[0]);
            run(p, c[0], c[1], false);
            std::vector<BP> right = side;
            for (BP& b : right)
            {
               b.c[0] += U[1] - U[0];
               if (s.per[0] <= 0) b.p = s.At(b.c[0], b.c[1]);
            }
            p.insert(p.end(), right.begin(), right.end());
            const size_t top = p.size();
            run(p, c[2], c[3], false);
            if (s.per[1] > 0) // v closes too: the top row is the bottom one again
               for (size_t i = top, j = top - right.size() - 1; i < p.size() && j > 0; i++, j--)
                  p[i].p = p[j].p;
            for (size_t i = side.size(); i-- > 1;)
               p.push_back(side[i]);
            polys.push_back(p);
         }
         else if (!winding.empty())
         {
            const int a = winding[0].wind[0] != 0 ? 0 : 1, o = 1 - a;
            const double P = s.per[a];
            auto forward = [&](Loop& L) { if (L.wind[a] < 0) std::reverse(L.pts.begin(), L.pts.end()); };
            Loop A = winding[0], B;
            // Left of the bound is inside (seen along the face's own side).
            const bool up = (A.wind[a] > 0) == (a == 0) ? same : !same;
            for (size_t i = 1; i < winding.size() && B.pts.empty(); i++)
               if (winding[i].wind[a] != 0)
                  B = winding[i];
            forward(A);
            if (!B.pts.empty())
               forward(B);
            else
            {
               // Only one bound goes round: the face runs on to the pole, or to the surface's end.
               double end = up ? s.hi[o] : s.lo[o];
               if (s.kind == Surface::Cone || (std::fabs(end) >= kInf && !s.pole[o].empty()))
                  end = s.pole[o][0];
               for (const double q : s.pole[o])
                  if ((q > A.pts[0].c[o]) == up && s.kind == Surface::Revolve)
                     end = q;
               if (std::fabs(end) >= kInf || s.per[o] > 0)
                  return out;
               BP q, z;
               q.c[a] = A.pts[0].c[a]; z.c[a] = q.c[a] + P;
               q.c[o] = z.c[o] = end;
               q.p = z.p = s.At(q.c[0], q.c[1]);
               B.pts.push_back(q);
               run(B.pts, q, z, false);
            }
            const int n = (int)A.pts.size(), k = (int)B.pts.size();
            if (s.per[o] > 0) // a ring of a torus: the other bound is the one reached going the right way
            {
               const double gap = B.pts[0].c[o] - A.pts[0].c[o], Q = s.per[o];
               double want = gap - std::floor(gap / Q) * Q;
               if (!up) want -= Q;
               for (BP& b : B.pts) b.c[o] += want - gap;
            }
            std::vector<BP> best;
            for (int t = 0; t < 24 && best.empty(); t++)
            {
               const int i = (int)((long long)t * n / 24) % n;
               int j = 0;
               double near2 = kInf;
               for (int q = 0; q < k; q++)
               {
                  double g = B.pts[q].c[a] - A.pts[i].c[a];
                  g -= std::round(g / P) * P;
                  if (std::fabs(g) < near2) { near2 = std::fabs(g); j = q; }
               }
               const double shift = std::round((A.pts[i].c[a] - B.pts[j].c[a]) / P) * P;
               BP b0 = B.pts[j];
               b0.c[a] += shift;
               bool clear = true;
               for (const Loop& L : loops)
                  for (size_t q = 0, w = L.pts.size() - 1; q < L.pts.size() && clear; w = q++)
                     for (int m = -2; m <= 2; m++)
                        clear = clear && !Cross2(A.pts[i].c, b0.c, L.pts[q].c, L.pts[w].c, m * P, a);
               if (!clear && t + 1 < 24)
                  continue;
               std::vector<BP> cut;
               run(cut, A.pts[i], b0, false);
               for (int q = 0; q <= n; q++)
               {
                  BP b = A.pts[(i + q) % n];
                  if (i + q >= n) b.c[a] += P;
                  best.push_back(b);
               }
               for (BP b : cut) { b.c[a] += P; best.push_back(b); }
               for (int q = k; q >= 0; q--)
               {
                  BP b = B.pts[(j + q) % k];
                  b.c[a] += shift + (j + q >= k ? P : 0);
                  best.push_back(b);
               }
               for (size_t q = cut.size(); q-- > 0;)
                  best.push_back(cut[q]);
            }
            polys.push_back(best);
         }
         // Holes move by whole turns into the outer bound.
         size_t big = 0;
         if (polys.empty())
            for (size_t i = 1; i < loops.size(); i++)
               if (std::fabs(Area(loops[i].pts)) > std::fabs(Area(loops[big].pts)))
                  big = i;
         if (polys.empty())
            std::swap(loops[0], loops[big]);
         for (size_t i = 0; i < loops.size(); i++)
         {
            if (!polys.empty() && (s.per[0] > 0 || s.per[1] > 0))
            {
               bool done = false;
               for (int g = 0; g < 25 && !done; g++)
               {
                  const int gu = (g % 5 + 2) % 5 - 2, gv = (g / 5 + 2) % 5 - 2;
                  if ((gu != 0 && s.per[0] <= 0) || (gv != 0 && s.per[1] <= 0))
                     continue;
                  int in = 0;
                  for (const BP& b : loops[i].pts)
                     in += Inside(polys[0], b.c[0] + gu * s.per[0], b.c[1] + gv * s.per[1]);
                  if (in * 2 > (int)loops[i].pts.size())
                  {
                     for (BP& b : loops[i].pts) { b.c[0] += gu * s.per[0]; b.c[1] += gv * s.per[1]; }
                     done = true;
                  }
               }
            }
            polys.push_back(loops[i].pts);
         }
         // Along a pole one place in space is a whole row in u, v: give it as many points as any other row.
         for (std::vector<BP>& p : polys)
         {
            std::vector<BP> more;
            for (size_t i = 0; i < p.size(); i++)
            {
               const BP &b = p[i], &n = p[(i + 1) % p.size()];
               more.push_back(b);
               if (b.pole != 0 && b.pole == n.pole)
                  run(more, b, n, false);
            }
            p.swap(more);
         }
         Fill(s, polys, step, same, out);
         return out;
      }

      void Fill(const Surface& s, const std::vector<std::vector<BP>>& polys, const double* step, bool same, Mesh1& out) const
      {
         double lo[2] = { kInf, kInf }, hi[2] = { -kInf, -kInf };
         size_t edgesN = 0;
         for (const auto& p : polys)
         {
            edgesN += p.size();
            for (const BP& b : p)
               for (int m = 0; m < 2; m++) { lo[m] = std::min(lo[m], b.c[m] / step[m]); hi[m] = std::max(hi[m], b.c[m] / step[m]); }
         }
         if (!(hi[0] > lo[0]) || !(hi[1] > lo[1]))
            return;
         // Everything below is in steps, so "one apart" means the same everywhere; at most 60,000 of them.
         double k[2] = { 1 / step[0], 1 / step[1] };
         const double many = (hi[0] - lo[0]) * (hi[1] - lo[1]) / 60000;
         if (many > 1)
            for (int m = 0; m < 2; m++) { const double q = std::sqrt(many); k[m] /= q; lo[m] /= q; hi[m] /= q; }
         PlanarMesh mesh(lo[0], lo[1], hi[0], hi[1]);
         std::vector<const BP*> at(3, nullptr);
         std::vector<std::array<double, 2>> uv(3);
         auto put = [&](double u, double v, const BP* b)
         {
            const int i = mesh.Add(u * k[0], v * k[1]);
            if (i >= (int)uv.size()) { uv.push_back({ u, v }); at.push_back(b); }
            return i;
         };
         std::vector<std::array<int, 2>> segs;
         segs.reserve(edgesN);
         for (const auto& p : polys)
         {
            std::vector<int> ids;
            for (const BP& b : p)
               ids.push_back(put(b.c[0], b.c[1], &b));
            for (size_t i = 0; i < ids.size(); i++)
               segs.push_back({ ids[i], ids[(i + 1) % ids.size()] });
         }
         bool clean = true;
         for (const auto& e : segs)
            clean = mesh.Constrain(e[0], e[1]) && clean;

         auto inside = [&](double u, double v)
         {
            bool in = false;
            for (const auto& p : polys)
               in ^= Inside(p, u, v);
            return in;
         };
         // The grid inside the bounds, away from them.
         const int gw = (int)std::floor(hi[0] - lo[0]), gh = (int)std::floor(hi[1] - lo[1]);
         if (s.kind != Surface::Plane && gw + gh >= 2)
         {
            const int W = std::max(2, (int)std::ceil(hi[0] - lo[0])), H = std::max(1, (int)std::ceil(hi[1] - lo[1]));
            const double sx = (hi[0] - lo[0]) / W, sy = (hi[1] - lo[1]) / H;
            std::vector<unsigned char> near2((size_t)(W + 1) * (H + 1), 0);
            for (const auto& e : segs)
            {
               const double ax = mesh.X(e[0]), ay = mesh.Y(e[0]), bx = mesh.X(e[1]), by = mesh.Y(e[1]);
               const int n = std::max(1, (int)std::ceil(std::hypot(bx - ax, by - ay) * 4));
               for (int i = 0; i <= n; i++)
               {
                  const double x = (ax + (bx - ax) * i / n - lo[0]) / sx, y = (ay + (by - ay) * i / n - lo[1]) / sy;
                  for (int gy = (int)std::floor(y); gy <= (int)std::floor(y) + 1; gy++)
                     for (int gx = (int)std::floor(x); gx <= (int)std::floor(x) + 1; gx++)
                        if (gx >= 0 && gy >= 0 && gx <= W && gy <= H && std::hypot(gx - x, gy - y) < 0.4)
                           near2[(size_t)gy * (W + 1) + gx] = 1;
               }
            }
            std::vector<double> xs;
            for (int gy = 1; gy < H; gy++)
            {
               const double y = (lo[1] + gy * sy) / k[1];
               xs.clear();
               for (const auto& p : polys)
                  for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
                     if ((p[i].c[1] > y) != (p[j].c[1] > y))
                        xs.push_back((p[j].c[0] - p[i].c[0]) * (y - p[i].c[1]) / (p[j].c[1] - p[i].c[1]) + p[i].c[0]);
               std::sort(xs.begin(), xs.end());
               for (size_t i = 0; i + 1 < xs.size(); i += 2)
                  for (int gx = std::max(1, (int)std::ceil((xs[i] * k[0] - lo[0]) / sx)); gx < W && (lo[0] + gx * sx) / k[0] < xs[i + 1]; gx++)
                     if (!near2[(size_t)gy * (W + 1) + gx])
                        put((lo[0] + gx * sx) / k[0], y, nullptr);
            }
         }

         // In or out: spread from one test per region that the bounds cut off.
         std::vector<signed char> in;
         auto sortOut = [&]
         {
            const auto& T = mesh.Tris();
            in.assign(T.size(), -1);
            std::vector<int> todo;
            for (size_t t = 0; t < T.size(); t++)
            {
               if (in[t] >= 0)
                  continue;
               // The region's largest triangle answers for it.
               std::vector<int> region = { (int)t };
               in[t] = 2;
               int best = (int)t;
               double area = -1;
               for (size_t i = 0; i < region.size(); i++)
               {
                  const auto& q = T[region[i]];
                  const double A = std::fabs((mesh.X(q.v[1]) - mesh.X(q.v[0])) * (mesh.Y(q.v[2]) - mesh.Y(q.v[0])) -
                                             (mesh.Y(q.v[1]) - mesh.Y(q.v[0])) * (mesh.X(q.v[2]) - mesh.X(q.v[0])));
                  if (A > area) { area = A; best = region[i]; }
                  if (clean)
                     for (int e = 0; e < 3; e++)
                        if (!(q.fixed >> e & 1) && q.n[e] >= 0 && in[q.n[e]] < 0) { in[q.n[e]] = 2; region.push_back(q.n[e]); }
               }
               const auto& q = T[best];
               const signed char yes = inside((mesh.X(q.v[0]) + mesh.X(q.v[1]) + mesh.X(q.v[2])) / 3 / k[0],
                                              (mesh.Y(q.v[0]) + mesh.Y(q.v[1]) + mesh.Y(q.v[2])) / 3 / k[1]);
               for (int i : region)
                  in[i] = yes;
            }
         };
         sortOut();

         // Where a triangle's edge still leaves the surface, put the surface's point in.
         if (s.kind != Surface::Plane)
            for (int pass = 0; pass < 5; pass++)
            {
               std::vector<std::array<double, 2>> more;
               const auto& T = mesh.Tris();
               for (size_t t = 0; t < T.size(); t++)
                  for (int e = 0; e < 3; e++)
                  {
                     const int o = T[t].n[e];
                     if (in[t] != 1 || o < (int)t || (T[t].fixed >> e & 1))
                        continue;
                     const int a = T[t].v[(e + 1) % 3], b = T[t].v[(e + 2) % 3];
                     if (a < 3 || b < 3)
                        continue;
                     auto pos = [&](int i) { return at[i] ? at[i]->p : s.At(uv[i][0], uv[i][1]); };
                     const V3 pa = pos(a), pb = pos(b);
                     const double u = (uv[a][0] + uv[b][0]) / 2, v = (uv[a][1] + uv[b][1]) / 2;
                     const V3 na = s.Normal(uv[a][0], uv[a][1]);
                     const V3 off = s.At(u, v) - (pa + pb) * 0.5;
                     if (std::fabs(Dot(off, na)) > chord * 1.6 && Len(pb - pa) > chord * 4)
                        more.push_back({ u, v });
                  }
               if (more.empty() || mesh.Tris().size() + more.size() * 2 > 400000)
                  break;
               for (const auto& q : more)
                  put(q[0], q[1], nullptr);
               sortOut();
            }

         std::vector<int> to(uv.size(), -1);
         const auto& T = mesh.Tris();
         auto vertex = [&](int i)
         {
            if (to[i] >= 0)
               return to[i];
            to[i] = (int)out.p.size();
            out.p.push_back(at[i] ? at[i]->p : s.At(uv[i][0], uv[i][1]));
            out.n.push_back(s.Normal(uv[i][0], uv[i][1]) * (same ? 1 : -1));
            out.uv.push_back({ (float)uv[i][0], (float)uv[i][1] });
            return to[i];
         };
         for (size_t t = 0; t < T.size(); t++)
         {
            if (in[t] != 1 || T[t].v[0] < 3 || T[t].v[1] < 3 || T[t].v[2] < 3)
               continue;
            const int a = vertex(T[t].v[0]), b = vertex(T[t].v[1]), c = vertex(T[t].v[2]);
            const V3 &p = out.p[a], &q = out.p[b], &r = out.p[c];
            if (Len(p - q) < eps * 0.01 || Len(q - r) < eps * 0.01 || Len(r - p) < eps * 0.01)
               continue; // the points of a pole
            out.idx.push_back(a);
            out.idx.push_back(same ? b : c);
            out.idx.push_back(same ? c : b);
         }
         // Picture coordinates in file units along both ways, so a pattern is not stretched.
         V3 a, b;
         s.At((lo[0] + hi[0]) / 2 / k[0], (lo[1] + hi[1]) / 2 / k[1], &a, &b);
         for (auto& q : out.uv) { q[0] *= (float)Len(a); q[1] *= (float)Len(b); }
         out.ok = !out.idx.empty();
      }

      // ---- products --------------------------------------------------------------------------------------------

      struct Paint { float c[3] = { 0, 0, 0 }; float alpha = 1; bool has = false; };
      std::unordered_map<int, Paint> paint; // by the item it is put on

      void FindPaint(int id, Paint& out, int depth) const
      {
         if (out.has || depth > 12)
            return;
         const auto it = d.ents.find(id);
         if (it == d.ents.end())
            return;
         for (unsigned i = 0; i < it->second.recs; i++)
         {
            const Rec& r = d.recs[it->second.rec + i];
            if (r.type == "CURVE_STYLE" || r.type == "POINT_STYLE" || r.type == "SURFACE_STYLE_BOUNDARY" || r.type == "SURFACE_STYLE_PARAMETER_LINE")
               return;
            if (r.type == "COLOUR_RGB")
            {
               for (int c = 0; c < 3; c++)
                  out.c[c] = (float)std::clamp(d.At(&r, 1 + c).num, 0.0, 1.0);
               out.has = true;
               return;
            }
            if (r.type == "DRAUGHTING_PRE_DEFINED_COLOUR" || r.type == "PRE_DEFINED_COLOUR")
            {
               const std::string n = Text(d.At(&r, 0));
               auto has = [&](const char* w) { return n == w; };
               out.c[0] = has("red") || has("yellow") || has("magenta") || has("white") ? 1.0f : 0.0f;
               out.c[1] = has("green") || has("yellow") || has("cyan") || has("white") ? 1.0f : 0.0f;
               out.c[2] = has("blue") || has("magenta") || has("cyan") || has("white") ? 1.0f : 0.0f;
               out.has = true;
               return;
            }
            std::function<void(const Val&)> walk = [&](const Val& v)
            {
               if (v.kind == Val::Ref) FindPaint((int)v.num, out, depth + 1);
               else if (v.kind == Val::List)
                  for (unsigned k = 0; k < v.count; k++)
                     walk(d.At(v, k));
            };
            for (unsigned k = 0; k < r.count; k++)
            {
               const Val v = d.At(&r, k);
               if (v.kind == Val::List || v.kind == Val::Ref)
                  walk(v);
            }
         }
      }
      void FindAlpha(int id, float& alpha, int depth) const
      {
         const auto it = d.ents.find(id);
         if (it == d.ents.end() || depth > 12)
            return;
         const Rec& r = d.recs[it->second.rec];
         if (r.type == "SURFACE_STYLE_TRANSPARENT") { alpha = (float)std::clamp(1 - d.At(&r, 0).num, 0.0, 1.0); return; }
         std::function<void(const Val&)> walk = [&](const Val& v)
         {
            if (v.kind == Val::Ref) FindAlpha((int)v.num, alpha, depth + 1);
            else if (v.kind == Val::List)
               for (unsigned k = 0; k < v.count; k++)
                  walk(d.At(v, k));
         };
         for (unsigned k = 0; k < r.count; k++)
            walk(d.At(&r, k));
      }

      struct Solid { int id; std::string name; std::vector<std::pair<int, bool>> faces; double rad, mm; std::vector<int> owners; };
      void Shell(int id, bool flip, std::vector<std::pair<int, bool>>& out, std::vector<int>& owners, int depth = 0) const
      {
         const Rec* r = d.First(id);
         if (r == nullptr || depth > 6)
            return;
         owners.push_back(id);
         if (r->type == "ORIENTED_CLOSED_SHELL" || r->type == "ORIENTED_OPEN_SHELL")
            return Shell(Id(d.At(r, 2)), flip != !Yes(d.At(r, 3)), out, owners, depth + 1);
         const Val l = d.At(r, 1);
         for (unsigned i = 0; i < l.count; i++)
         {
            int f = Id(d.At(l, i));
            bool turned = flip;
            if (const Rec* o = d.Get(f, "ORIENTED_FACE")) { turned = turned != !Yes(d.At(o, 3)); f = Id(d.At(o, 2)); }
            out.push_back({ f, turned });
         }
      }
      bool ReadSolid(int id, Solid& s) const
      {
         const Rec* r = d.First(id);
         if (r == nullptr)
            return false;
         s.id = id;
         s.name = Text(d.At(r, 0));
         s.owners = { id };
         if (r->type == "MANIFOLD_SOLID_BREP" || r->type == "FACETED_BREP" || r->type == "BREP_WITH_VOIDS")
         {
            Shell(Id(d.At(r, 1)), false, s.faces, s.owners);
            const Val v = d.At(r, 2);
            for (unsigned i = 0; r->type == "BREP_WITH_VOIDS" && i < v.count; i++)
               Shell(Id(d.At(v, i)), false, s.faces, s.owners);
         }
         else if (r->type == "SHELL_BASED_SURFACE_MODEL" || r->type == "FACE_BASED_SURFACE_MODEL")
         {
            const Val v = d.At(r, 1);
            for (unsigned i = 0; i < v.count; i++)
               Shell(Id(d.At(v, i)), false, s.faces, s.owners);
         }
         return !s.faces.empty();
      }

      Units ReadUnits(int context) const
      {
         Units u;
         const Val l = d.At(d.Get(context, "GLOBAL_UNIT_ASSIGNED_CONTEXT"), 0);
         for (unsigned i = 0; i < l.count; i++)
         {
            const int id = Id(d.At(l, i));
            const bool length = d.Get(id, "LENGTH_UNIT") != nullptr, angle = d.Get(id, "PLANE_ANGLE_UNIT") != nullptr;
            if (!length && !angle)
               continue;
            std::string name;
            const double f = UnitSize(id, name, 0);
            if (length) { u.mm = f * 1000; u.name = name; }
            else u.rad = f;
         }
         return u;
      }
      double UnitSize(int id, std::string& name, int depth) const
      {
         if (depth > 6)
            return 1;
         if (const Rec* c = d.Get(id, "CONVERSION_BASED_UNIT"))
         {
            const Rec* m = d.First(Id(d.At(c, 1)));
            for (unsigned i = 0; i < d.ents.at(Id(d.At(c, 1))).recs && m && m->count < 2; i++)
               m++;
            std::string base;
            const double f = d.At(m, 0).num * UnitSize(Id(d.At(m, 1)), base, depth + 1);
            name = Text(d.At(c, 0));
            for (char& ch : name) ch = (char)std::tolower((unsigned char)ch);
            return f;
         }
         if (const Rec* s = d.Get(id, "SI_UNIT"))
         {
            static const std::pair<const char*, std::pair<double, const char*>> kP[] = {
               { "MILLI", { 1e-3, "mm" } }, { "CENTI", { 1e-2, "cm" } }, { "DECI", { 1e-1, "dm" } }, { "MICRO", { 1e-6, "um" } },
               { "NANO", { 1e-9, "nm" } }, { "KILO", { 1e3, "km" } } };
            const std::string_view p = d.At(s, 0).text;
            name = "m";
            for (const auto& q : kP)
               if (p == q.first) { name = q.second.second; return q.second.first; }
         }
         return 1;
      }

      template <class F>
      static void Everyone(size_t n, F&& f)
      {
         std::atomic<size_t> next{ 0 };
         const unsigned k = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
         std::vector<std::thread> crew;
         auto work = [&] { for (size_t i; (i = next++) < n;) f(i); };
         for (unsigned i = 1; i < k && n > 8; i++)
            crew.emplace_back(work);
         work();
         for (std::thread& t : crew)
            t.join();
      }

      bool Run(const std::string& text, int detail, StepImport::File& out, std::string& error)
      {
         if (!d.Parse(text)) { error = "not a STEP file"; return false; }

         struct Child { int product; Frame place; };
         std::unordered_map<int, std::vector<int>> repOf;     // PRODUCT_DEFINITION -> its representations
         std::unordered_map<int, int> ownerOf;                // the other way
         std::unordered_map<int, std::vector<int>> beside;    // representations that stand for the same thing
         std::unordered_map<int, std::vector<Child>> kids;
         std::unordered_map<int, std::pair<int, Frame>> placed; // NAUO -> transform
         std::set<int> isChild;
         std::vector<int> products, nauos;
         std::unordered_map<int, std::string> nameOf;

         for (const int id : d.order)
         {
            if (const Rec* r = d.Get(id, "SHAPE_DEFINITION_REPRESENTATION"))
            {
               const Rec* pds = d.First(Id(d.At(r, 0)));
               const int pd = Id(d.At(pds, 2));
               const Rec* p = d.First(pd);
               if (p != nullptr && p->type.substr(0, 18) == "PRODUCT_DEFINITION")
               {
                  repOf[pd].push_back(Id(d.At(r, 1)));
                  ownerOf[Id(d.At(r, 1))] = pd;
               }
            }
            else if (d.Get(id, "NEXT_ASSEMBLY_USAGE_OCCURRENCE") != nullptr) nauos.push_back(id);
            else if (const Rec* p = d.Get(id, "PRODUCT_DEFINITION"))
            {
               products.push_back(id);
               const Rec* form = d.First(Id(d.At(p, 2)));
               const Rec* prod = d.First(Id(d.At(form, 2)));
               std::string n = Text(d.At(prod, 1));
               nameOf[id] = n.empty() ? Text(d.At(prod, 0)) : n;
            }
            else if (const Rec* p2 = d.Get(id, "PRODUCT_DEFINITION_WITH_ASSOCIATED_DOCUMENTS"))
            {
               products.push_back(id);
               nameOf[id] = Text(d.At(d.First(Id(d.At(d.First(Id(d.At(p2, 2))), 2))), 1));
            }
            else if (d.Get(id, "REPRESENTATION_RELATIONSHIP") || d.Get(id, "SHAPE_REPRESENTATION_RELATIONSHIP"))
            {
               if (d.Get(id, "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION") == nullptr)
               {
                  const Rec* rr = d.Get(id, "REPRESENTATION_RELATIONSHIP");
                  if (rr == nullptr) rr = d.Get(id, "SHAPE_REPRESENTATION_RELATIONSHIP");
                  const int a = Id(d.At(rr, 2)), b = Id(d.At(rr, 3));
                  if (a != 0 && b != 0) { beside[a].push_back(b); beside[b].push_back(a); }
               }
            }
            else if (d.Get(id, "STYLED_ITEM") || d.Get(id, "OVER_RIDING_STYLED_ITEM"))
            {
               const Rec* s = d.Get(id, "STYLED_ITEM");
               if (s == nullptr) s = d.Get(id, "OVER_RIDING_STYLED_ITEM");
               Paint p;
               const Val l = d.At(s, 1);
               for (unsigned i = 0; i < l.count && !p.has; i++)
               {
                  FindPaint(Id(d.At(l, i)), p, 0);
                  FindAlpha(Id(d.At(l, i)), p.alpha, 0);
               }
               if (p.has)
                  paint[Id(d.At(s, 2))] = p;
            }
         }
         for (const int id : d.order)
            if (const Rec* r = d.Get(id, "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION"))
            {
               const int rel = Id(d.At(r, 0));
               const int usage = Id(d.At(d.First(Id(d.At(r, 1))), 2));
               const Rec* rr = d.Get(rel, "REPRESENTATION_RELATIONSHIP");
               const Rec* tr = d.Get(rel, "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION");
               const Rec* it = d.Get(Id(d.At(tr, 0)), "ITEM_DEFINED_TRANSFORMATION");
               const Rec* n = d.Get(usage, "NEXT_ASSEMBLY_USAGE_OCCURRENCE");
               if (it == nullptr || n == nullptr)
                  continue;
               Frame a = Axis(Id(d.At(it, 2))), b = Axis(Id(d.At(it, 3)));
               // Some writers name the parent first.
               const auto own = ownerOf.find(Id(d.At(rr, 2)));
               if (own != ownerOf.end() && own->second == Id(d.At(n, 3)))
                  std::swap(a, b);
               placed[usage] = { 1, Then(b, Undo(a)) };
            }
         for (const int id : nauos)
         {
            const Rec* n = d.Get(id, "NEXT_ASSEMBLY_USAGE_OCCURRENCE");
            const auto p = placed.find(id);
            if (p == placed.end())
               continue; // placed as a mapped item instead
            kids[Id(d.At(n, 3))].push_back({ Id(d.At(n, 4)), p->second.second });
            isChild.insert(Id(d.At(n, 4)));
         }

         // The placed solids, walking down from the products nobody uses.
         struct Item { int solid; Frame at; std::string name; Paint over; };
         std::vector<Item> items;
         std::vector<Solid> solids;
         std::unordered_map<int, int> solidAt;
         std::set<int> seenReps;
         std::function<void(int, const Frame&, const std::string&, const Paint&, int, std::set<int>&)> rep =
            [&](int id, const Frame& at, const std::string& name, const Paint& over, int depth, std::set<int>& path)
         {
            const Rec* r = d.First(id);
            if (r == nullptr || depth > 32 || !path.insert(id).second)
               return;
            seenReps.insert(id);
            const Val l = d.At(r, 1);
            const Units u = ReadUnits(Id(d.At(r, 2)));
            const auto mine = paint.find(id);
            const Paint col = over.has ? over : mine != paint.end() ? mine->second : Paint();
            for (unsigned i = 0; i < l.count; i++)
            {
               const int it = Id(d.At(l, i));
               if (const Rec* m = d.Get(it, "MAPPED_ITEM"))
               {
                  const Rec* map = d.Get(Id(d.At(m, 1)), "REPRESENTATION_MAP");
                  const int target = Id(d.At(map, 1));
                  const Frame place = Then(at, Then(Axis(Id(d.At(m, 2))), Undo(Axis(Id(d.At(map, 0))))));
                  const auto own = ownerOf.find(target);
                  const auto c = paint.find(it);
                  rep(target, place, own != ownerOf.end() && !nameOf[own->second].empty() ? nameOf[own->second] : name,
                      c != paint.end() ? c->second : col, depth + 1, path);
                  continue;
               }
               const auto have = solidAt.find(it);
               int k = have != solidAt.end() ? have->second : -1;
               if (k < 0)
               {
                  Solid s;
                  if (!ReadSolid(it, s))
                     continue;
                  s.rad = u.rad; s.mm = u.mm;
                  if (out.unit.empty()) out.unit = u.name;
                  k = solidAt[it] = (int)solids.size();
                  solids.push_back(std::move(s));
               }
               items.push_back({ k, at, name, col });
            }
            const auto b = beside.find(id);
            if (b != beside.end())
               for (const int o : b->second)
                  if (ownerOf.find(o) == ownerOf.end())
                     rep(o, at, name, col, depth + 1, path);
            path.erase(id);
         };
         std::function<void(int, const Frame&, int)> product = [&](int pd, const Frame& at, int depth)
         {
            if (depth > 32)
               return;
            for (const int r : repOf[pd])
            {
               std::set<int> path;
               rep(r, at, nameOf[pd], Paint(), 0, path);
            }
            for (const Child& c : kids[pd])
               product(c.product, Then(at, c.place), depth + 1);
         };
         for (const int pd : products)
            if (isChild.count(pd) == 0)
               product(pd, Frame(), 0);
         if (items.empty()) // no products, or none that lead anywhere: every shape there is
            for (const int id : d.order)
            {
               const Rec* r = d.First(id);
               if (r != nullptr && r->type.size() > 20 && r->type.find("SHAPE_REPRESENTATION") != std::string_view::npos &&
                   r->type.find("RELATIONSHIP") == std::string_view::npos && r->type.find("DEFINITION") == std::string_view::npos &&
                   seenReps.count(id) == 0)
               {
                  std::set<int> path;
                  rep(id, Frame(), Text(d.At(r, 0)), Paint(), 0, path);
               }
            }
         if (items.empty()) { error = "the STEP file has no solids or surfaces"; return false; }

         // The size of it all, from the corners of the solids where they stand.
         std::vector<int> edgeIds, faceIds;
         std::unordered_map<int, double> edgeRad;
         V3 lo{ kInf, kInf, kInf }, hi{ -kInf, -kInf, -kInf };
         std::vector<std::vector<V3>> corners(solids.size());
         for (size_t k = 0; k < solids.size(); k++)
            for (const auto& [f, flip] : solids[k].faces)
            {
               if (!faceRad.emplace(f, solids[k].rad).second)
                  continue;
               faceIds.push_back(f);
               const Val b = d.At(d.First(f), 1);
               for (unsigned i = 0; i < b.count; i++)
               {
                  const int loop = Id(d.At(d.First(Id(d.At(b, i))), 1));
                  const Val e = d.At(d.Get(loop, "EDGE_LOOP"), 1);
                  for (unsigned j = 0; j < e.count; j++)
                  {
                     const Rec* o = d.Get(Id(d.At(e, j)), "ORIENTED_EDGE");
                     const int ec = Id(d.At(o, 3));
                     uses[ec].push_back({ f, Yes(d.At(o, 4)) == Yes(d.At(d.First(Id(d.At(b, i))), 2)) });
                     if (ec == 0 || !edgeRad.emplace(ec, solids[k].rad).second)
                        continue;
                     edgeIds.push_back(ec);
                     const Rec* r = d.Get(ec, "EDGE_CURVE");
                     for (int v = 1; v <= 2; v++)
                        corners[k].push_back(Vertex(Id(d.At(r, v))));
                  }
                  const Val p = d.At(d.Get(loop, "POLY_LOOP"), 1);
                  for (unsigned j = 0; j < p.count; j++)
                     corners[k].push_back(Triple(Id(d.At(p, j))));
               }
               const Rec* sr = d.First(Id(d.At(d.First(f), 2))); // a round face may have one corner only: its radius counts
               if (sr != nullptr && (sr->type == "SPHERICAL_SURFACE" || sr->type == "TOROIDAL_SURFACE"))
               {
                  const V3 c = Axis(Id(d.At(sr, 1))).o;
                  const double q = d.At(sr, 2).num + d.At(sr, 3).num;
                  for (int s = -1; s <= 1; s += 2)
                     corners[k].push_back(c + V3{ q * s, q * s, q * s });
               }
            }
         for (const Item& i : items)
            for (const V3& c : corners[i.solid])
            {
               const V3 p = i.at.Out(c);
               lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
               hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
            }
         size = std::max({ hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-9 });
         eps = size * 1e-7;
         static const double kTurn[] = { 30, 20, 12, 7, 4 }, kChord[] = { 800, 1600, 3000, 7000, 16000 };
         detail = std::clamp(detail, 1, 5) - 1;
         turn = kTurn[detail] * kPi / 180;
         chord = size / kChord[detail];

         std::vector<std::vector<V3>> cut(edgeIds.size());
         Everyone(edgeIds.size(), [&](size_t i) { cut[i] = CutEdge(edgeIds[i], edgeRad.at(edgeIds[i])); });
         for (size_t i = 0; i < edgeIds.size(); i++)
            edges[edgeIds[i]] = std::move(cut[i]);
         std::vector<Mesh1> made(faceIds.size());
         Everyone(faceIds.size(), [&](size_t i) { made[i] = CutFace(faceIds[i], faceRad.at(faceIds[i])); });
         for (size_t i = 0; i < faceIds.size(); i++)
         {
            out.badFaces += !made[i].ok;
            faces[faceIds[i]] = std::move(made[i]);
         }
         out.faces = (int)faceIds.size();

         std::set<std::string> taken;
         std::map<std::string, std::set<int>> howMany; // different solids under one name, not copies of one
         for (const Item& i : items)
            howMany[i.name].insert(i.solid);
         V3 blo{ kInf, kInf, kInf }, bhi{ -kInf, -kInf, -kInf };
         for (const Item& i : items)
         {
            const Solid& s = solids[i.solid];
            StepImport::Part part;
            // Several solids in one product: their own names tell them apart, when they have any.
            part.name = howMany[i.name].size() > 1 && !s.name.empty() && s.name != i.name && s.name != "NONE" ? s.name : i.name;
            if (part.name.empty())
               part.name = "Part";
            const std::string plain = part.name;
            for (int n = 2; !taken.insert(part.name).second; n++)
               part.name = plain + " " + std::to_string(n);
            Paint base = i.over;
            for (const int o : s.owners)
               if (const auto p = paint.find(o); p != paint.end()) { base = p->second; break; }
            // The first coloured face speaks for a part with no colour of its own.
            bool mixed = false;
            for (const auto& [f, flip] : s.faces)
               if (const auto p = paint.find(f); p != paint.end())
               {
                  if (!base.has) base = p->second;
                  mixed = mixed || std::memcmp(p->second.c, base.c, sizeof(base.c)) != 0;
               }
            part.hasColor = base.has;
            if (base.has) { std::copy(base.c, base.c + 3, part.color); part.opacity = base.alpha; }
            const double m = s.mm / 1000;
            for (const auto& [f, flip] : s.faces)
            {
               const Mesh1& g = faces[f];
               const unsigned first = (unsigned)part.vertices.size();
               const auto p = paint.find(f);
               for (size_t v = 0; v < g.p.size(); v++)
               {
                  const V3 q = i.at.Out(g.p[v]) * m, n = i.at.Turn(g.n[v]) * (flip ? -1 : 1);
                  Platform::ModelVertex o;
                  o.px = (float)q.x; o.py = (float)q.y; o.pz = (float)q.z;
                  o.nx = (float)n.x; o.ny = (float)n.y; o.nz = (float)n.z;
                  o.u = (float)(g.uv[v][0] / size); o.v = (float)(g.uv[v][1] / size);
                  part.vertices.push_back(o);
                  if (mixed)
                  {
                     const float* c = p != paint.end() ? p->second.c : part.color;
                     part.vertexColor.insert(part.vertexColor.end(), c, c + 3);
                  }
                  blo = { std::min(blo.x, q.x), std::min(blo.y, q.y), std::min(blo.z, q.z) };
                  bhi = { std::max(bhi.x, q.x), std::max(bhi.y, q.y), std::max(bhi.z, q.z) };
               }
               for (size_t t = 0; t + 2 < g.idx.size(); t += 3)
               {
                  part.indices.push_back(first + g.idx[t]);
                  part.indices.push_back(first + g.idx[t + (flip ? 2 : 1)]);
                  part.indices.push_back(first + g.idx[t + (flip ? 1 : 2)]);
               }
            }
            if (!part.indices.empty())
               out.parts.push_back(std::move(part));
         }
         if (out.parts.empty()) { error = "none of the STEP file's faces could be read"; return false; }
         out.size[0] = (float)((bhi.x - blo.x) * 1000);
         out.size[1] = (float)((bhi.y - blo.y) * 1000);
         out.size[2] = (float)((bhi.z - blo.z) * 1000);
         return true;
      }
   };
}

namespace StepImport
{
   size_t File::Bytes() const
   {
      size_t n = 0;
      for (const Part& p : parts)
         n += p.vertices.size() * sizeof(Platform::ModelVertex) + p.indices.size() * 4 + p.vertexColor.size() * 4;
      return n;
   }

   bool Read(const std::string& text, int detail, File& out, std::string& error)
   {
      out = File();
      Reader r;
      return r.Run(text, detail, out, error);
   }

   const File* ReadCached(const std::string& path, int detail, std::string& error)
   {
      static AssetCache<File> caches[5] = { AssetCache<File>(256ull << 20), AssetCache<File>(256ull << 20), AssetCache<File>(256ull << 20),
                                            AssetCache<File>(256ull << 20), AssetCache<File>(256ull << 20) };
      static File last;
      AssetCache<File>& cache = caches[std::clamp(detail, 1, 5) - 1];
      if (const File* hit = cache.Get(path))
         return hit;
      std::ifstream in(AppPaths::FsPath(path), std::ios::binary);
      if (!in) { error = "could not open the STEP file"; return nullptr; }
      std::stringstream text;
      text << in.rdbuf();
      if (!Read(text.str(), detail, last, error))
         return nullptr;
      cache.Put(path, last, last.Bytes());
      if (const File* kept = cache.Get(path))
      {
         last = File();
         return kept;
      }
      return &last;
   }
}
