// INFINITE_SIMSPEED: the simulation speed ruler (PLAN_SIM_10X, block S0).
//
// Steps big versions of the physics cases in-process, with the transport
// moved the way playback moves it (30 frames a second), and prints one line
// per case:
//
//   SIMSPEED case=cloth_100 sim_s=2.00 wall_ms=812.4 ms_per_sim_s=406.2 hash=0x...
//
// ms_per_sim_s is wall time per simulated second (lower is faster; under 1000
// is faster than real time). hash covers every output vertex (positions as
// bits), so two builds that print the same hash computed the same simulation
// to the bit. Cases with "new_" need knobs only newer builds have; an older
// build ignores the knob and the hash says so.
//
//   INFINITE_SIMSPEED=1                run every case
//   INFINITE_SIMSPEED_ONLY=cloth_100,rb_250   just those
//   INFINITE_SIMSPEED_WIND=1           a gusty Wind Field blows on every cloth and particle case
//   INFINITE_SIMSPEED_PNG=DIR          saves the last picture of the smoke cases there
//   INFINITE_SIMSPEED_SET=cloth.parallelSolve=1,rigid.sleeping=1   knobs for an A/B
//
// GL cases (fluid, particles) run when a GL context is current
// (RunSimSpeedGl, from the GL-ready dispatch in Startup.cpp).
#include "app/AppShared.h"
#include "core/Mesh.h"
#include "core/Transport.h"
#include "core/GLUtil.h"
#include "nodes/SimulationNodes.h"
#include "nodes/RigidBodyNode.h"
#include "nodes/FluidNode.h"
#include "nodes/WindFieldNode.h"
#include "nodes/SandNode.h"
#include "nodes/LiquidNode.h"
#include "nodes/SmokeNode.h"
#include "gl3.h"
#include "stb_image_write.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace app
{
namespace
{
   int gSpeedFrame = 4000000;

   struct MeshProbe : public IGeometrySource
   {
      Mesh mesh;
      Mat4 matrix;
      unsigned long long rev = NextMeshRevision();
      const Mesh& GetMesh() override { return mesh; }
      unsigned long long MeshRevision() override { return rev; }
      Mat4 GetModelMatrix() const override { return matrix; }
      Material GetMaterial() const override { return Material(); }
   };

   // Sets a parameter by its saved name, through the same visitor the patch
   // loader uses, so the ruler compiles against builds that lack a knob.
   struct SetParam : public ParamVisitor
   {
      std::string name;
      double value = 0.0;
      bool found = false;
      void Float(const char* n, float& v) override { if (name == n) { v = (float)value; found = true; } }
      void Int(const char* n, int& v) override { if (name == n) { v = (int)value; found = true; } }
      void Bool(const char* n, bool& v) override { if (name == n) { v = value != 0.0; found = true; } }
      void Text(const char*, std::string&) override {}
      void Color(const char*, float*) override {}
   };

   bool Set(INode& node, const char* name, double value)
   {
      SetParam s;
      s.name = name;
      s.value = value;
      node.VisitParams(s);
      return s.found;
   }

   // INFINITE_SIMSPEED_SET=kind.param=value,... applied to every node of that kind.
   void ApplyOverrides(INode& node, const char* kind)
   {
      const char* env = getenv("INFINITE_SIMSPEED_SET");
      if (env == nullptr)
         return;
      std::string all = env;
      size_t at = 0;
      while (at < all.size())
      {
         size_t comma = all.find(',', at);
         if (comma == std::string::npos)
            comma = all.size();
         const std::string item = all.substr(at, comma - at);
         at = comma + 1;
         const size_t dot = item.find('.'), eq = item.find('=');
         if (dot == std::string::npos || eq == std::string::npos || eq < dot)
            continue;
         if (item.substr(0, dot) != kind)
            continue;
         const std::string pname = item.substr(dot + 1, eq - dot - 1);
         const double v = atof(item.c_str() + eq + 1);
         if (!Set(node, pname.c_str(), v))
            printf("SIMSPEED note: %s has no param %s (this build)\n", kind, pname.c_str());
      }
   }

   // The Wind Field INFINITE_SIMSPEED_WIND=1 patches into a case, or null.
   IGeometrySource* TestWind()
   {
      if (getenv("INFINITE_SIMSPEED_WIND") == nullptr)
         return nullptr;
      static WindFieldNode wind;
      wind.vortex = 3.0f;
      return &wind;
   }

   bool Wanted(const char* name)
   {
      const char* only = getenv("INFINITE_SIMSPEED_ONLY");
      if (only == nullptr || *only == 0)
         return true;
      const std::string list = std::string(",") + only + ",";
      return list.find(std::string(",") + name + ",") != std::string::npos;
   }

   unsigned long long HashMesh(const Mesh& m)
   {
      unsigned long long h = 1469598103934665603ULL;
      auto mix = [&](const void* p, size_t n) {
         const unsigned char* b = (const unsigned char*)p;
         for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
      };
      for (const Vertex& v : m.vertices)
      {
         mix(&v.px, sizeof(float));
         mix(&v.py, sizeof(float));
         mix(&v.pz, sizeof(float));
      }
      return h;
   }

   unsigned long long HashNormals(const Mesh& m)
   {
      unsigned long long h = 1469598103934665603ULL;
      for (const Vertex& v : m.vertices)
         for (const float* f : { &v.nx, &v.ny, &v.nz })
         {
            unsigned int bits;
            memcpy(&bits, f, 4);
            h ^= bits;
            h *= 1099511628211ULL;
         }
      return h;
   }

   // A sheet in the XZ plane, n x n points, size metres across, at height y.
   Mesh Sheet(int n, float size, float y)
   {
      Mesh m;
      for (int j = 0; j < n; j++)
         for (int i = 0; i < n; i++)
         {
            Vertex v;
            v.px = -size * 0.5f + size * (float)i / (float)(n - 1);
            v.pz = -size * 0.5f + size * (float)j / (float)(n - 1);
            v.py = y;
            v.nx = 0; v.ny = 1; v.nz = 0;
            v.u = (float)i / (float)(n - 1);
            v.v = (float)j / (float)(n - 1);
            m.vertices.push_back(v);
         }
      for (int j = 0; j + 1 < n; j++)
         for (int i = 0; i + 1 < n; i++)
         {
            const unsigned a = (unsigned)(j * n + i), b = a + 1, c = a + (unsigned)n, d = c + 1;
            m.indices.insert(m.indices.end(), { a, c, b, b, c, d });
         }
      return m;
   }

   Mesh Ball(int seg, int rings, float r, float cx, float cy, float cz)
   {
      Mesh m;
      for (int j = 0; j <= rings; j++)
      {
         const float th = 3.14159265f * (float)j / (float)rings;
         for (int i = 0; i <= seg; i++)
         {
            const float ph = 6.2831853f * (float)i / (float)seg;
            Vertex v;
            v.nx = std::sin(th) * std::cos(ph);
            v.ny = std::cos(th);
            v.nz = std::sin(th) * std::sin(ph);
            v.px = cx + r * v.nx; v.py = cy + r * v.ny; v.pz = cz + r * v.nz;
            m.vertices.push_back(v);
         }
      }
      for (int j = 0; j < rings; j++)
         for (int i = 0; i < seg; i++)
         {
            const unsigned a = (unsigned)(j * (seg + 1) + i), b = a + 1, c = a + (unsigned)(seg + 1), d = c + 1;
            m.indices.insert(m.indices.end(), { a, b, c, b, d, c });
         }
      return m;
   }

   // count cubes (edge e) in a lattice, each its own piece, turned a little.
   Mesh Cubes(int count, float e, float spacing, int perRow)
   {
      Mesh m;
      for (int k = 0; k < count; k++)
      {
         const int ix = k % perRow, iz = (k / perRow) % perRow, iy = k / (perRow * perRow);
         const float cx = ((float)ix - (perRow - 1) * 0.5f) * spacing + (iy % 2) * 0.07f;
         const float cz = ((float)iz - (perRow - 1) * 0.5f) * spacing - (iy % 2) * 0.05f;
         const float cy = 0.4f + (float)iy * spacing;
         const float ang = 0.3f * (float)((k * 7) % 11) / 11.0f;
         const float ca = std::cos(ang), sa = std::sin(ang);
         auto put = [&](float x, float y, float z, float nx, float ny, float nz) {
            Vertex v;
            v.px = cx + ca * x - sa * z; v.py = cy + y; v.pz = cz + sa * x + ca * z;
            v.nx = ca * nx - sa * nz; v.ny = ny; v.nz = sa * nx + ca * nz;
            m.vertices.push_back(v);
         };
         const float h = e * 0.5f;
         const float faces[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
         for (const auto& f : faces)
         {
            // two axes across the face: x faces use y, y faces use z, z faces use x
            const float u[3] = { f[2] != 0 ? 1.0f : 0.0f, f[0] != 0 ? 1.0f : 0.0f, f[1] != 0 ? 1.0f : 0.0f };
            const float w[3] = { f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0] };
            const unsigned base = (unsigned)m.vertices.size();
            for (int c = 0; c < 4; c++)
            {
               const float su = (c == 0 || c == 3) ? -1.0f : 1.0f, sw = (c < 2) ? -1.0f : 1.0f;
               put(h * (f[0] + su * u[0] + sw * w[0]), h * (f[1] + su * u[1] + sw * w[1]), h * (f[2] + su * u[2] + sw * w[2]),
                   f[0], f[1], f[2]);
            }
            m.indices.insert(m.indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
         }
      }
      return m;
   }

   struct Clock
   {
      std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
      double Ms() const { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
   };

   // Plays the transport from 0 to `seconds` at 30 fps, cooking `node` each frame.
   double Play(INode& node, double seconds, double fromSeconds = 0.0)
   {
      Transport& tr = Transport::Instance();
      const double beatsPerSecond = tr.Tempo() / 60.0;
      const int frames = (int)std::lround(seconds * 30.0);
      const int first = (int)std::lround(fromSeconds * 30.0);
      Clock c;
      for (int f = first; f <= frames; f++)
      {
         tr.SeekBeats((double)f / 30.0 * beatsPerSecond);
         node.CookIfNeeded(gSpeedFrame++);
      }
      return c.Ms();
   }

   void Report(const char* name, double simSeconds, double wallMs, unsigned long long hash, const char* extra = "")
   {
      printf("SIMSPEED case=%s sim_s=%.2f wall_ms=%.1f ms_per_sim_s=%.1f hash=0x%016llx%s%s\n", name, simSeconds, wallMs,
             wallMs / std::max(1e-9, simSeconds), hash, *extra ? " " : "", extra);
      fflush(stdout);
   }

   void ClothCase(const char* name, int n, float size, const Mesh* colliderMesh, double seconds, int pin)
   {
      if (!Wanted(name))
         return;
      MeshProbe sheet;
      sheet.mesh = Sheet(n, size, 1.3f);
      MeshProbe col;
      ClothNode cloth;
      cloth.input = &sheet;
      cloth.pinMode = pin;
      cloth.iterations = 20;
      cloth.stiffness = 1.0f;
      cloth.bending = 0.15f;
      cloth.groundEnabled = true;
      cloth.groundHeight = 0.0f;
      cloth.colliderDistance = 0.035f;
      cloth.colliderFriction = 5.0f;
      if (colliderMesh)
      {
         col.mesh = *colliderMesh;
         cloth.collider = &col;
      }
      cloth.windSource = TestWind();
      ApplyOverrides(cloth, "cloth");
      Transport::Instance().SeekBeats(0.0);
      const double ms = Play(cloth, seconds);
      char extra[96];
      snprintf(extra, sizeof extra, "points=%d tris=%zu normals=0x%016llx", n * n, cloth.ColliderTriangleCount(), HashNormals(cloth.GetMesh()));
      Report(name, seconds, ms, HashMesh(cloth.GetMesh()), extra);
   }

   // Furthest any vertex of one mesh is from the same vertex of the other.
   float Furthest(const Mesh& a, const Mesh& b)
   {
      if (a.vertices.size() != b.vertices.size())
         return INFINITY;
      float most = 0.0f;
      for (size_t i = 0; i < a.vertices.size(); i++)
      {
         const Vertex& p = a.vertices[i];
         const Vertex& q = b.vertices[i];
         most = std::max(most, std::hypot(p.px - q.px, p.py - q.py, p.pz - q.pz));
      }
      return most;
   }

   // Scrub: play to 2 s, then put the playhead back to 1 s. A cache resumes from
   // a key state near 1 s; without one the sheet starts over at the playhead.
   void ClothScrubCase()
   {
      const char* name = "cloth_scrub";
      if (!Wanted(name))
         return;
      const Mesh ball = Ball(64, 32, 0.5f, 0.0f, 0.5f, 0.0f);
      MeshProbe sheet, col;
      sheet.mesh = Sheet(100, 2.0f, 1.3f);
      col.mesh = ball;
      auto make = [&](ClothNode& c) {
         c.input = &sheet; c.collider = &col; c.pinMode = ClothNode::kPinNone; c.iterations = 20; c.stiffness = 1.0f;
         c.groundEnabled = true; c.groundHeight = 0.0f; c.colliderDistance = 0.035f; c.colliderFriction = 5.0f;
         Set(c, "useCache", 1.0);   // new builds; older ones have no cache
         ApplyOverrides(c, "cloth");
      };
      ClothNode straight, scrub;
      make(straight);
      make(scrub);
      Transport& tr = Transport::Instance();
      tr.SeekBeats(0.0);
      Play(straight, 1.0);
      tr.SeekBeats(0.0);
      Play(scrub, 2.0);
      Clock c;
      tr.SeekBeats(1.0 * tr.Tempo() / 60.0);
      scrub.CookIfNeeded(gSpeedFrame++);
      const double ms = c.Ms();
      const bool same = HashMesh(straight.GetMesh()) == HashMesh(scrub.GetMesh());
      char extra[96];
      snprintf(extra, sizeof extra, "scrub_matches_straight=%d off_by=%g", same ? 1 : 0, Furthest(straight.GetMesh(), scrub.GetMesh()));
      Report(name, 1.0, ms, HashMesh(scrub.GetMesh()), extra);
   }

   void RigidCase(const char* name, int count, double seconds, int maxBodies)
   {
      if (!Wanted(name))
         return;
      MeshProbe src;
      src.mesh = Cubes(count, 0.4f, 0.55f, count >= 1000 ? 10 : 5);
      RigidBodyNode rb;
      rb.input = &src;
      rb.groundEnabled = true;
      rb.groundHeight = 0.0f;
      rb.wallsEnabled = true;
      rb.wallSize = count >= 1000 ? 3.5f : 2.0f;
      rb.bounce = 0.1f;
      rb.useCache = false;
      if (maxBodies > 0 && !Set(rb, "maxBodies", (double)maxBodies))
         printf("SIMSPEED note: no maxBodies knob in this build; bodies past 256 are lumped\n");
      ApplyOverrides(rb, "rigid");
      Transport::Instance().SeekBeats(0.0);
      const double ms = Play(rb, seconds);
      char extra[64];
      snprintf(extra, sizeof extra, "bodies=%zu", rb.BodyCount());
      Report(name, seconds, ms, HashMesh(rb.GetMesh()), extra);
   }

   void RigidScrubCase()
   {
      const char* name = "rb_scrub";
      if (!Wanted(name))
         return;
      MeshProbe src;
      src.mesh = Cubes(64, 0.4f, 0.55f, 4);
      RigidBodyNode straight, scrub;
      for (RigidBodyNode* r : { &straight, &scrub })
      {
         r->input = &src; r->groundEnabled = true; r->groundHeight = 0.0f; r->wallsEnabled = true; r->wallSize = 2.0f;
         ApplyOverrides(*r, "rigid");
      }
      Transport& tr = Transport::Instance();
      tr.SeekBeats(0.0);
      Play(straight, 1.0);
      tr.SeekBeats(0.0);
      Play(scrub, 2.0);
      Clock c;
      tr.SeekBeats(1.0 * tr.Tempo() / 60.0);
      scrub.CookIfNeeded(gSpeedFrame++);
      const double ms = c.Ms();
      char extra[64];
      snprintf(extra, sizeof extra, "scrub_matches_straight=%d off_by=%g", HashMesh(straight.GetMesh()) == HashMesh(scrub.GetMesh()) ? 1 : 0,
               Furthest(straight.GetMesh(), scrub.GetMesh()));
      Report(name, 1.0, ms, HashMesh(scrub.GetMesh()), extra);
   }
}

void RunSimSpeed()
{
   Transport& tr = Transport::Instance();
   tr.SetPlaying(false);
   tr.SetTempo(120.0f);
   printf("SIMSPEED begin\n");
   ClothCase("cloth_small", 21, 2.0f, nullptr, 3.0, ClothNode::kPinCorners);
   const Mesh ball = Ball(64, 32, 0.5f, 0.0f, 0.5f, 0.0f);
   const Mesh denseBall = Ball(256, 128, 0.6f, 0.0f, 0.6f, 0.0f);
   ClothCase("cloth_100", 100, 2.0f, &ball, 2.0, ClothNode::kPinNone);
   ClothCase("cloth_dense", 48, 2.4f, &denseBall, 2.0, ClothNode::kPinNone);
   ClothCase("cloth_300", 300, 2.4f, &ball, 1.0, ClothNode::kPinNone);
   ClothScrubCase();
   RigidCase("rb_64", 64, 3.0, 0);
   RigidCase("rb_250", 250, 3.0, 0);
   RigidCase("new_rb_1000", 1000, 2.0, 2000);
   RigidScrubCase();
   printf("SIMSPEED end\n");
   fflush(stdout);
}

namespace
{
   unsigned long long HashTexture(unsigned int tex, int w, int h)
   {
      unsigned int fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
      std::vector<float> px((size_t)w * h * 4);
      glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, px.data());
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glDeleteFramebuffers(1, &fbo);
      unsigned long long hsh = 1469598103934665603ULL;
      for (float f : px)
      {
         unsigned int bits;
         memcpy(&bits, &f, 4);
         hsh ^= bits;
         hsh *= 1099511628211ULL;
      }
      return hsh;
   }

   void FluidCase(const char* name, int resolution, int frames)
   {
      if (!Wanted(name))
         return;
      FluidNode fluid;
      fluid.resolution = resolution;
      fluid.stirrer = 1;
      ApplyOverrides(fluid, "fluid");
      fluid.CookIfNeeded(gSpeedFrame++);   // shaders and targets
      glFinish();
      Clock c;
      for (int i = 1; i < frames; i++)
         fluid.CookIfNeeded(gSpeedFrame++);
      glFinish();
      const double ms = c.Ms();
      char extra[96];
      snprintf(extra, sizeof extra, "out=%dx%d divergence=%.6f", fluid.GetOutputWidth(), fluid.GetOutputHeight(), fluid.MeasureDivergence());
      // Fluid steps once per cook, timed as 60 fps.
      Report(name, (double)(frames - 1) / 60.0, ms, HashTexture(fluid.GetOutputTexture(), fluid.GetOutputWidth(), fluid.GetOutputHeight()), extra);
   }

   void ParticleCase(const char* name, int count, double seconds)
   {
      if (!Wanted(name))
         return;
      ParticleSystemNode ps;
      ps.maxParticles = count;
      ps.emitRate = (float)count / 2.0f;
      ps.lifetime = 2.5f;
      ps.turbulence = 1.0f;
      ps.initialSpeed = 2.0f;
      ps.windSource = TestWind();
      ApplyOverrides(ps, "particles");
      Transport& tr = Transport::Instance();
      tr.SeekBeats(0.0);
      ps.CookIfNeeded(gSpeedFrame++);
      glFinish();
      const double beatsPerSecond = tr.Tempo() / 60.0;
      Clock c;
      const int frames = (int)std::lround(seconds * 30.0);
      for (int f = 1; f <= frames; f++)
      {
         tr.SeekBeats((double)f / 30.0 * beatsPerSecond);
         ps.CookIfNeeded(gSpeedFrame++);
      }
      glFinish();
      const double ms = c.Ms();
      const std::vector<Particle>* cloud = ps.GetPointCloud();
      unsigned long long h = 1469598103934665603ULL;
      size_t alive = 0;
      if (cloud)
         for (const Particle& p : *cloud)
         {
            if (!p.alive)
               continue;
            alive++;
            for (const float* f : { &p.px, &p.py, &p.pz })
            {
               unsigned int bits;
               memcpy(&bits, f, 4);
               h ^= bits;
               h *= 1099511628211ULL;
            }
         }
      char extra[80];
      snprintf(extra, sizeof extra, "gpu=%d alive=%zu", ps.OnGpu() ? 1 : 0, alive);
      Report(name, seconds, ms, h, extra);
   }

   void SavePicture(const char* name, unsigned int tex, int w, int h)
   {
      const char* dir = getenv("INFINITE_SIMSPEED_PNG");
      if (dir == nullptr || tex == 0)
         return;
      unsigned int fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
      std::vector<unsigned char> px((size_t)w * h * 3), flipped(px.size());
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glDeleteFramebuffers(1, &fbo);
      const size_t row = (size_t)w * 3;
      for (int y = 0; y < h; y++)
         memcpy(&flipped[(size_t)y * row], &px[(size_t)(h - 1 - y) * row], row);
      stbi_write_png((std::string(dir) + "/" + name + ".png").c_str(), w, h, 3, flipped.data(), (int)row);
   }

   void SmokeCase(const char* name, int detail, bool fire, bool ball, double seconds)
   {
      if (!Wanted(name))
         return;
      MeshProbe solid;
      SmokeNode smoke;
      smoke.detail = detail;
      if (fire)
      {
         smoke.fuel = 6.0f;
         smoke.smoke = 0.5f;
      }
      if (ball)
      {
         solid.mesh = Ball(48, 24, 0.35f, 0.0f, 0.4f, 0.0f);
         smoke.collider = &solid;
      }
      smoke.windSource = TestWind();
      ApplyOverrides(smoke, "smoke");
      const int steps = (int)std::lround(seconds * 60.0);
      smoke.CookIfNeeded(gSpeedFrame++);   // the first cook starts the simulation over
      Clock c;
      const bool ok = smoke.Step(steps);
      const double ms = c.Ms();
      const float* f = smoke.Solver().Fields();
      unsigned long long h = 1469598103934665603ULL;
      double total = 0.0, flame = 0.0;
      size_t bad = 0;
      if (ok)
         for (size_t i = 0; i < smoke.Solver().Cells(); i++)
         {
            for (int k = 0; k < 4; k++)
            {
               unsigned int bits;
               memcpy(&bits, &f[i * 4 + k], 4);
               h = (h ^ bits) * 1099511628211ULL;
               bad += std::isfinite(f[i * 4 + k]) ? 0 : 1;
            }
            total += f[i * 4];
            flame += f[i * 4 + 3];
         }
      Clock picture;
      smoke.CookIfNeeded(gSpeedFrame++);
      glFinish();
      const double drawMs = picture.Ms();
      SavePicture(name, smoke.GetOutputTexture(), smoke.GetOutputWidth(), smoke.GetOutputHeight());
      char extra[220];
      snprintf(extra, sizeof extra, "ok=%d grid=%dx%dx%d leak=%.4f smoke=%.1f flame=%.2f bad=%zu picture_ms=%.1f gpu=%d %s", ok ? 1 : 0,
               smoke.Solver().Nx(), smoke.Solver().Ny(), smoke.Solver().Nz(), ok ? smoke.Solver().Leak() : -1.0f, total, flame, bad,
               drawMs, simc::OnGpu() ? 1 : 0, ok ? "" : simc::LastError().substr(0, 60).c_str());
      Report(name, seconds, ms, h, extra);
      if (!ok)
         printf("SIMSPEED error: %s\n", simc::LastError().c_str());
   }

   // Liquid and Sand: the simulation, then its skin (or points) drawn by Render 3D.
   void BoxCase(const char* name, SimBoxNode& box, const char* prefix, bool ball, double seconds)
   {
      if (!Wanted(name))
         return;
      MeshProbe solid;
      if (ball)
      {
         solid.mesh = Ball(48, 24, 0.3f, 0.0f, -0.5f, 0.0f);
         box.collider = &solid;
      }
      box.windSource = TestWind();
      ApplyOverrides(box, prefix);
      box.CookIfNeeded(gSpeedFrame++);   // the first cook starts the simulation over
      const size_t born = box.Solver().Count();
      Clock c;
      const bool ok = box.Step((int)std::lround(seconds * 60.0));
      const double ms = c.Ms();
      const auto* p = box.Solver().Positions().As<simshared::float4>();
      const size_t count = ok ? box.Solver().Count() : 0;
      unsigned long long h = 1469598103934665603ULL;
      size_t bad = 0;
      float top = 0.0f;
      double middle = 0.0;
      for (size_t i = 0; i < count; i++)
      {
         const float v[3] = { p[i].x, p[i].y, p[i].z };
         for (float f : v)
         {
            unsigned int bits;
            memcpy(&bits, &f, 4);
            h = (h ^ bits) * 1099511628211ULL;
            bad += std::isfinite(f) ? 0 : 1;
         }
         top = std::max(top, p[i].y);
         middle += p[i].y;
      }
      Clock look;
      const bool skinned = box.Skin();
      const double skinMs = look.Ms();
      Render3DNode render;
      IGeometrySource* saved = box.collider;
      if (IGeometrySource** slot = render.GeometryInputSlot(0))
         *slot = &box;
      if (ball)
         if (IGeometrySource** slot = render.GeometryInputSlot(1))
            *slot = saved;
      render.CookIfNeeded(gSpeedFrame++);
      render.CookIfNeeded(gSpeedFrame++);
      glFinish();
      SavePicture(name, render.GetOutputTexture(), render.GetOutputWidth(), render.GetOutputHeight());
      char extra[220];
      snprintf(extra, sizeof extra, "ok=%d born=%zu now=%zu top=%.1f middle=%.2f bad=%zu skin=%d tris=%zu skin_ms=%.1f gpu=%d", ok ? 1 : 0,
               born, count, top, count ? middle / (double)count : 0.0, bad, skinned ? 1 : 0, box.GetMesh().indices.size() / 3, skinMs, simc::OnGpu() ? 1 : 0);
      Report(name, seconds, ms, h, extra);
      if (!ok || !skinned)
         printf("SIMSPEED error: %s\n", simc::LastError().c_str());
   }
}

void RunSimSpeedGl()
{
   Transport& tr = Transport::Instance();
   tr.SetPlaying(false);
   tr.SetTempo(120.0f);
   printf("SIMSPEED begin gl\n");
   FluidCase("fluid_full", 0, 121);
   FluidCase("fluid_half", 1, 121);
   ParticleCase("pt_100k", 100000, 2.0);
   ParticleCase("pt_1m", 1000000, 2.0);
   SmokeCase("smoke_96", 96, false, true, 3.0);
   SmokeCase("fire_96", 96, true, false, 3.0);
   SmokeCase("smoke_160", 160, false, false, 2.0);
   {
      LiquidNode water;
      BoxCase("liquid_64", water, "liquid", true, 1.0);
   }
   {
      LiquidNode honey;
      honey.thickness = 0.3f;
      honey.pool = 0.0f;
      BoxCase("liquid_thick", honey, "liquid", true, 1.0);
   }
   {
      SandNode sand;
      BoxCase("sand_64", sand, "sand", true, 1.5);
   }
   {
      SandNode snow;
      snow.kind = GranularSolver::kSnow;
      std::copy_n(SandNode::KindColor(snow.kind), 3, snow.color);
      snow.show = SimBoxNode::kSurface;
      BoxCase("snow_64", snow, "sand", true, 1.5);
   }
   printf("SIMSPEED end gl\n");
   fflush(stdout);
}
}
