// The moving-light ruler (INFINITE_LIGHTMOVETEST=<folder>, plan 3d-goals B0): one closed two-room scene in which a lamp
// goes out, a door opens, a partition slides, a ball crosses the floor or the camera turns, drawn live frame by frame.
// For each case, with "light follows" off and on, it reports
//   settle   frames after the change until the picture is within 5 % of where it ends up
//   lag      how far the picture is from the finished one halfway through the move (0 = none, 1 = the whole change)
//   flicker  how much a pixel still moves once everything is at rest
//   ms       time per frame
// and writes PPMs: live frames, the live look at rest, and the path traced picture. tools/blender-ab/lightmove.py runs it,
// renders the same rooms in Cycles and EEVEE, and scores them with FLIP.
#include "app/AppShared.h"
#include "core/Mesh.h"
#include <chrono>
#include <functional>

namespace app
{
namespace
{
   // One mesh made of axis-aligned boxes, one material: a render takes four objects, a room has a dozen walls.
   struct Boxes : GeometryNode
   {
      Mesh mesh;
      unsigned long long revision = NextMeshRevision();
      Boxes(float r, float g, float b, float rough = 0.8f)
      {
         color[0] = r; color[1] = g; color[2] = b;
         metallic = 0.0f; roughness = rough;
      }
      void Add(float x0, float y0, float z0, float x1, float y1, float z1)
      {
         const float lo[3] = { x0, y0, z0 }, hi[3] = { x1, y1, z1 };
         for (int axis = 0; axis < 3; axis++)
            for (int side = 0; side < 2; side++)
            {
               const int u = (axis + 1) % 3, v = (axis + 2) % 3;
               const unsigned base = (unsigned)mesh.vertices.size();
               for (int k = 0; k < 4; k++)
               {
                  float p[3], n[3] = { 0, 0, 0 };
                  p[axis] = side ? hi[axis] : lo[axis];
                  p[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
                  p[v] = (k >= 2) ? hi[v] : lo[v];
                  n[axis] = side ? 1.0f : -1.0f;
                  Vertex w;
                  w.px = p[0]; w.py = p[1]; w.pz = p[2];
                  w.nx = n[0]; w.ny = n[1]; w.nz = n[2];
                  mesh.vertices.push_back(w);
               }
               for (int t : { 0, 1, 2, 0, 2, 3 })
                  mesh.indices.push_back(base + (unsigned)(side ? t : (4 - t) % 4)); // wound the other way on the low side
            }
      }
      const Mesh& GetMesh() override { return mesh; }
      unsigned long long MeshRevision() override { return revision; }
   };

   struct Moment
   {
      float lampA = 1.0f;  // the main room's lamp
      float door = 0.0f;   // 0 shut, 1 open
      float wall = 0.0f;   // the partition's slide
      float ball = 0.0f;
      float turn = 0.0f;   // the camera
   };

   struct Case
   {
      const char* name;
      int moving; // frames the change takes
      std::function<Moment(float)> at;
   };

   using Pixels = std::vector<float>;

   // 8 x 8 block means: what the light does, with the grain averaged out.
   Pixels Blocks(const Pixels& px, int w, int h)
   {
      const int bw = w / 8, bh = h / 8;
      Pixels out((size_t)bw * bh * 3, 0.0f);
      for (int y = 0; y < bh * 8; y++)
         for (int x = 0; x < bw * 8; x++)
            for (int c = 0; c < 3; c++)
               out[((size_t)(y / 8) * bw + x / 8) * 3 + c] += px[((size_t)y * w + x) * 4 + c] / 64.0f;
      return out;
   }

   double Apart(const Pixels& a, const Pixels& b)
   {
      double s = 0.0;
      for (size_t i = 0; i < a.size() && i < b.size(); i++)
         s += std::fabs(a[i] - b[i]);
      return a.empty() ? 0.0 : s / (double)a.size();
   }

   void WritePpm(const std::string& path, const Pixels& px, int w, int h)
   {
      FILE* f = fopen(path.c_str(), "wb");
      if (f == nullptr)
         return;
      fprintf(f, "P6\n%d %d\n255\n", w, h);
      for (int y = h - 1; y >= 0; y--)
         for (int x = 0; x < w; x++)
            for (int c = 0; c < 3; c++)
               fputc((int)std::lround(std::clamp(px[((size_t)y * w + x) * 4 + c], 0.0f, 1.0f) * 255.0f), f);
      fclose(f);
   }
}

bool RunLightMoveTest(const char* folder)
{
   const std::string dir = folder;
   const int W = getenv("INFINITE_LIGHTMOVE_WIDTH") ? atoi(getenv("INFINITE_LIGHTMOVE_WIDTH")) : 640, H = W * 9 / 16;
   const char* only = getenv("INFINITE_LIGHTMOVE_ONLY");
   const bool truth = getenv("INFINITE_LIGHTMOVE_TRUTH") != nullptr;

   // Two rooms side by side, y up, metres. The main room is x -2..2; the lit side room x 2.1..5, behind a doorway.
   Boxes shell(0.78f, 0.77f, 0.74f), red(0.70f, 0.13f, 0.09f), mover(0.16f, 0.32f, 0.72f, 0.5f);
   shell.Add(-2.1f, -0.1f, -2.1f, 5.1f, 0.0f, 2.1f);     // floor
   shell.Add(-2.1f, 2.6f, -2.1f, 5.1f, 2.7f, 2.1f);      // ceiling
   shell.Add(-2.1f, 0.0f, -2.1f, 5.1f, 2.6f, -2.0f);     // back
   shell.Add(-2.1f, 0.0f, 2.0f, 5.1f, 2.6f, 2.1f);       // front, behind the camera
   shell.Add(5.0f, 0.0f, -2.0f, 5.1f, 2.6f, 2.0f);       // far right
   shell.Add(2.0f, 0.0f, -2.0f, 2.1f, 2.6f, -0.9f);      // the wall between, either side of the doorway
   shell.Add(2.0f, 0.0f, 0.1f, 2.1f, 2.6f, 2.0f);
   shell.Add(2.0f, 2.1f, -0.9f, 2.1f, 2.6f, 0.1f);       // over it
   shell.Add(-1.3f, 0.0f, -1.5f, -0.7f, 0.7f, -0.9f);    // a crate
   red.Add(-2.1f, 0.0f, -2.0f, -2.0f, 2.6f, 2.0f);
   GeometryNode ball;
   for (size_t i = 0; i < GeometryNode::ShapeNames().size(); i++)
      if (GeometryNode::ShapeNames()[i] == "Sphere")
         ball.shape = (int)i;
   ball.uniformScale = 0.6f;
   ball.color[0] = 0.85f; ball.color[1] = 0.82f; ball.color[2] = 0.78f;
   ball.metallic = 0.0f; ball.roughness = 0.35f;

   const std::vector<Case> cases = {
      { "still", 1, [](float) { return Moment(); } },
      { "lamp_off", 1, [](float t) { Moment m; m.door = 1.0f; m.lampA = t > 0.0f ? 0.0f : 1.0f; return m; } },
      { "door_open", 15, [](float t) { Moment m; m.lampA = 0.0f; m.door = t; return m; } },
      { "wall_moves", 30, [](float t) { Moment m; m.wall = t; return m; } },
      { "ball_rolls", 45, [](float t) { Moment m; m.ball = t; return m; } },
      { "camera_turns", 45, [](float t) { Moment m; m.turn = t; return m; } },
      { "fog_lamp_off", 1, [](float t) { Moment m; m.door = 1.0f; m.lampA = t > 0.0f ? 0.0f : 1.0f; return m; } },
      { "fog_door_open", 15, [](float t) { Moment m; m.lampA = 0.0f; m.door = t; return m; } },
   };

   unsigned int scratch = 0;
   int fnum = 1000;
   bool good = true;
   printf("[LIGHT MOVE] %dx%d\n", W, H);
   for (const Case& c : cases)
   {
      if (only != nullptr && std::string(only).find(c.name) == std::string::npos)
         continue;
      const bool wallCase = std::string(c.name) == "wall_moves";
      Render3DNode::Rig rig;
      rig.hasView = rig.hasProj = rig.hasLights = true;
      rig.proj = Mat4::Perspective(62.0f * 3.14159265f / 180.0f, (float)W / (float)H, 0.05f, 60.0f);
      mover.mesh = Mesh();
      if (wallCase)
         mover.Add(-0.05f, 0.0f, -0.6f, 0.05f, 1.7f, 0.6f);
      else
         mover.Add(2.0f, 0.0f, -0.9f, 2.1f, 2.1f, 0.1f); // the door
      mover.revision = NextMeshRevision();
      auto place = [&](const Moment& m)
      {
         mover.posX = wallCase ? -1.0f + 1.8f * m.wall : -0.0005f;
         mover.posZ = wallCase ? -0.4f : -1.05f * m.door;
         if (!wallCase && m.door > 0.0f)
            mover.posX = 0.11f; // it slides along the side room's face of the wall
         ball.posX = 0.3f + (wallCase ? 0.0f : 1.1f * m.ball) - (m.ball > 0.0f || !wallCase ? 0.6f : 0.0f);
         ball.posY = 0.3f; ball.posZ = wallCase ? 0.9f : -0.2f;
         const float a = 0.35f * m.turn;
         const float eye[3] = { -0.4f, 1.45f, 1.85f }, up[3] = { 0, 1, 0 };
         const float target[3] = { eye[0] + 3.0f * std::sin(a + 0.12f), 1.0f, eye[2] - 3.0f * std::cos(a + 0.12f) };
         rig.view = Mat4::LookAt(eye, target, up);
         std::memcpy(rig.eye, eye, 12);
         rig.lights.clear();
         Render3DNode::RigLight l;
         l.type = 1; l.falloff = -1.0f;
         l.vec[0] = -0.6f; l.vec[1] = 2.25f; l.vec[2] = -0.6f;
         l.color[1] = 0.9f; l.color[2] = 0.75f;
         l.intensity = 3.0f * m.lampA;
         rig.lights.push_back(l);
         l.vec[0] = 3.6f; l.vec[2] = -0.4f;
         l.color[0] = 0.8f; l.color[1] = 0.9f; l.color[2] = 1.0f;
         l.intensity = 5.0f;
         rig.lights.push_back(l);
         rig.revision++;
      };
      auto setUp = [&](Render3DNode& q, bool follow)
      {
         q.geometry[0] = &shell; q.geometry[1] = &red; q.geometry[2] = &mover; q.geometry[3] = &ball;
         q.width = (float)W; q.height = (float)H; q.samples = 0; q.hdr = false; q.tonemap = 0;
         q.envIntensity = 0.0f; q.rimIntensity = 0.0f; q.shadowsEnabled = true;
         q.ambientColor[0] = q.ambientColor[1] = q.ambientColor[2] = 0.0f;
         q.rig = &rig;
         q.liveEngine = true; q.liveEngineFeatures = 7;
         const bool fogCase = std::string(c.name).rfind("fog_", 0) == 0;
         q.fogDensity = fogCase ? 0.12f : 0.0f;
         q.fogColor[0] = 0.9f; q.fogColor[1] = 0.9f; q.fogColor[2] = 0.95f;
         q.fogAnisotropy = 0.4f;
         q.fogMin[0] = -2.2f; q.fogMax[0] = 5.2f; q.fogMin[1] = -0.2f; q.fogMax[1] = 2.8f; q.fogMin[2] = -2.2f; q.fogMax[2] = 2.2f;
         q.lightFollows = follow;
      };
      double ms = 0.0;
      auto frame = [&](Render3DNode& q, const Moment& m, bool read)
      {
         place(m);
         q.exposure = 1.0f + 0.0001f * (float)(fnum % 2); // a cook with nothing new would be skipped
         const auto t0 = std::chrono::steady_clock::now();
         q.CookIfNeeded(++fnum);
         glFinish();
         ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
         Pixels px;
         if (read)
            good = GLUtil::ReadTexturePixels(scratch, q.GetOutputTexture(), q.GetOutputWidth(), q.GetOutputHeight(), px) && good;
         return px;
      };
      const Moment before = c.at(0.0f), middle = c.at(0.5f), after = c.at(1.0f);
      const int kRest = 90;
      for (int follow = 0; follow < 2; follow++)
      {
         const std::string tag = dir + "/" + c.name + (follow ? "_on" : "_off");
         auto atRest = [&](const Moment& m)
         {
            Render3DNode q;
            setUp(q, follow != 0);
            for (int i = 0; i < 240; i++) frame(q, m, false);
            // Sixteen frames together: the picture it settles round, not one frame's grain.
            Pixels sum;
            for (int i = 0; i < 16; i++)
            {
               const Pixels px = frame(q, m, true);
               if (sum.empty()) sum.assign(px.size(), 0.0f);
               for (size_t k = 0; k < px.size(); k++) sum[k] += px[k] / 16.0f;
            }
            return sum;
         };
         const Pixels endPx = atRest(after);
         const Pixels end = Blocks(endPx, W, H), mid = Blocks(atRest(middle), W, H);
         WritePpm(tag + "_rest.ppm", endPx, W, H);

         Render3DNode q;
         setUp(q, follow != 0);
         for (int i = 0; i < 160; i++) frame(q, before, false);
         const Pixels start = Blocks(frame(q, before, true), W, H);
         const double change = Apart(start, end);
         double lag = 0.0, total = 0.0;
         int settle = -1;
         std::string curve;
         Pixels mean, sq;
         for (int i = 1; i <= c.moving + kRest; i++)
         {
            const float t = std::min(1.0f, (float)i / (float)c.moving);
            const bool half = c.moving > 1 && i == c.moving / 2;
            const Pixels px = frame(q, half ? middle : c.at(t), true);
            total += ms;
            const Pixels b = Blocks(px, W, H);
            if (half)
            {
               lag = Apart(b, mid) / std::max(1e-6, change);
               WritePpm(tag + "_mid.ppm", px, W, H);
            }
            const int past = i - c.moving;
            if (past >= 0)
            {
               // How much of the way from the old look is still to go. Grain does not lean either way, so it does not count.
               double along = 0.0, whole = 0.0;
               for (size_t k = 0; k < b.size() && k < start.size(); k++)
               {
                  const double way = start[k] - end[k];
                  along += (b[k] - end[k]) * way, whole += way * way;
               }
               const double e = whole > 1e-9 ? along / whole : 0.0;
               if (std::abs(e) > 0.05)
                  settle = -1;
               else if (settle < 0)
                  settle = past;
               if (past == 0 || past == 3 || past == 7 || past == 15 || past == 30 || past == 60)
               {
                  char n[48];
                  snprintf(n, sizeof n, "%s%d:%.3f", curve.empty() ? "" : " ", past, e);
                  curve += n;
                  WritePpm(tag + "_f" + std::to_string(past) + ".ppm", px, W, H);
               }
            }
            if (past > kRest - 32)
            {
               if (mean.empty()) { mean.assign(px.size(), 0.0f); sq = mean; }
               for (size_t k = 0; k < px.size(); k++) { mean[k] += px[k] / 32.0f; sq[k] += px[k] * px[k] / 32.0f; }
            }
         }
         double flicker = 0.0;
         for (size_t k = 0; k < mean.size(); k++)
            flicker += k % 4 == 3 ? 0.0 : std::sqrt(std::max(0.0f, sq[k] - mean[k] * mean[k]));
         flicker /= std::max<size_t>(1, mean.size() * 3 / 4);
         printf("LIGHTMOVE {\"case\":\"%s\",\"follow\":%d,\"change\":%.4f,\"settle\":%d,\"lag\":%.3f,\"flicker\":%.5f,\"ms\":%.2f,\"curve\":\"%s\"}\n",
                c.name, follow, change, std::string(c.name) == "still" ? 0 : settle, lag, flicker, total / (c.moving + kRest), curve.c_str());
         fflush(stdout);
      }
      if (truth)
      {
         Render3DNode q;
         setUp(q, false);
         q.liveEngineFeatures = 15; q.ptSamples = 1024; q.ptBounces = 12;
         for (int half = c.moving > 1 ? 1 : 0; half >= 0; half--)
         {
            place(half ? middle : after);
            q.exposure = 1.0f;
            for (int i = 0; i < 262; i++) q.CookIfNeeded(++fnum);
            Pixels px;
            good = GLUtil::ReadTexturePixels(scratch, q.GetOutputTexture(), q.GetOutputWidth(), q.GetOutputHeight(), px) && good;
            WritePpm(dir + "/" + c.name + (half ? "_truth_mid.ppm" : "_truth.ppm"), px, W, H);
         }
      }
   }
   printf(good ? "LIGHTMOVETEST PASS\n" : "LIGHTMOVETEST FAIL\n");
   return good;
}
}
