// Finds the reflex gains of the walker in three dimensions, and reports how well a set walks.
//
//   clang++ -std=c++17 -O3 -Isrc tools/walker/tune3.cpp src/core/Walker3.cpp src/core/Walker.cpp -o /tmp/walktune3
//   walktune3 search OUT.txt [--from IN.txt] [--rounds 300] [--goal upright|walk|turn|up|down|stairs] [--step 0.1] [--many 20] [--threads 4] [--seed 1]
//   walktune3 report IN.txt       the plan's ground cases and a quarter turn
//   walktune3 poses IN.txt CASE   a line per 1/30 s: hips, then hip, knee, ankle and toe of each leg
//   walktune3 export IN.txt src/core/Walker3Skill.gen.h
//
// Starts from the flat walker's own gains, so the search only has to learn to keep its balance sideways.
#include "core/Walker3.h"
#include "cma.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

using namespace Walker;
using Vec = std::vector<double>;

struct Case { const char* name; Ground ground; Push3 push; Turn turn; double seconds; };
static double Deg(double d) { return d * M_PI / 180; }
static std::vector<Case> Cases()
{
   std::vector<Case> c;
   Ground up; up.slope = std::tan(Deg(10));
   Ground down; down.slope = -up.slope;
   Ground stairs; stairs.stepRise = 0.10; stairs.stepRun = 0.35; stairs.steps = 8;
   c.push_back({ "flat", {}, {}, {}, 30 });
   c.push_back({ "up 10 deg", up, {}, {}, 15 });
   c.push_back({ "down 10 deg", down, {}, {}, 15 });
   c.push_back({ "stairs 10 cm", stairs, {}, {}, 15 });
   c.push_back({ "push 100 N", {}, { 5, 0.1, 100, 0 }, {}, 15 });
   c.push_back({ "push back 100 N", {}, { 5, 0.1, -100, 0 }, {}, 15 });
   c.push_back({ "push side 100 N", {}, { 5, 0.1, 0, 100 }, {}, 15 });
   c.push_back({ "turn right 90", {}, {}, { 4, 3, Deg(90) }, 15 });
   c.push_back({ "turn left 90", {}, {}, { 4, 3, Deg(-90) }, 15 });
   return c;
}

static Ground MakeField(int kind, double scale, int seed, double cx = 1.5, double cz = 0.0)
{
   auto f = std::make_shared<Field>();
   const double half = 0.5 * Field::kCell * (Field::kSide - 1);
   f->x0 = cx - half; f->z0 = cz - half;
   f->h.assign((size_t)Field::kSide * Field::kSide, 0.0f);
   const double p1 = (double)((seed * 37 + kind * 13) % 628) * 0.01;
   const double p2 = (double)((seed * 71 + kind * 29) % 628) * 0.01;
   for (int iz = 0; iz < Field::kSide; iz++)
   {
      const double z = f->z0 + iz * Field::kCell;
      for (int ix = 0; ix < Field::kSide; ix++)
      {
         const double x = f->x0 + ix * Field::kCell;
         double y = 0.0;
         if (kind == 1 && x > 2.0) y = (x - 2.0) * std::tan(Deg(6.0 * scale));
         else if (kind == 2 && x > 0.5) y = z * std::tan(Deg(4.0 * scale)) * std::min(1.0, (x - 0.5) / 1.5);
         else if (kind == 3 && x > 1.5) y = 0.05 * scale * (0.6 * std::sin(x * 1.9 + p1) + 0.4 * std::sin(z * 2.1 + p2));
         else if (kind == 4 && x > 2.0) y = (std::fmod(x - 2.0, 2.4) < 1.2 ? 0.08 * scale : 0.0);
         else if (kind == 5 && x > 2.0)
         {
            // Deterministic spatial hash so re-centering keeps the exact same rubble!
            std::uint64_t h = (std::uint64_t)(std::llround(x / Field::kCell) * 73856093LL)
                            ^ (std::uint64_t)(std::llround(z / Field::kCell) * 19349663LL)
                            ^ (std::uint64_t)(seed * 83492791u + 17u);
            h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
            const double u = (double)((h >> 40) & 0xFFFFFFu) / 16777216.0;
            y = 0.06 * scale * (u - 0.35);
         }
         else if (kind == 6 && x > 2.0) y = 0.05 * scale * std::min(20.0, std::floor((x - 2.0) / 0.35));
         else if (kind == 7 && x > 2.0) y = 0.10 * scale * std::min(20.0, std::floor((x - 2.0) / 0.35));
         else if (kind == 8 && x > 2.0) y = -(x - 2.0) * std::tan(Deg(6.0 * scale));
         f->h[(size_t)iz * Field::kSide + (size_t)ix] = (float)y;
      }
   }
   Ground g;
   g.field = f;
   return g;
}

static Report3 RunMixed(const Skill3& g, int kind, double scale, int seed, double seconds)
{
   Body3 b(g, MakeField(kind, scale, seed, 1.5, 0.0));
   const int total = (int)(seconds / kStep);
   for (int i = 0; i < total && !b.Fallen(); i++)
   {
      if (i > 0 && i % 1000 == 0)
      {
         const Pose3 p = b.Now();
         b.Stand(MakeField(kind, scale, seed, p.hips.x + 1.0, p.hips.z));
      }
      b.Step();
   }
   return b.Result();
}

static std::vector<Case> MixedCases(double scale = 1.0, int seed = 1)
{
   static const char* kNames[9] = { "flat", "up 6 deg", "side 4 deg", "rolling 5cm", "kerbs 8cm", "rubble 6cm", "stairs 5cm", "stairs 10cm", "down 6 deg" };
   std::vector<Case> c;
   for (int k = 0; k < 9; k++)
      c.push_back({ kNames[k], MakeField(k, scale, seed), {}, {}, 12 });
   return c;
}

static Skill3 Load(const char* path)
{
   Skill3 g;
   for (int f = 0; f < kFootings; f++) g.on[f] = StartGains3(Person().on[f]);
   std::ifstream in(path);
   std::string line;
   while (std::getline(in, line))
   {
      const size_t eq = line.find('=');
      if (eq == std::string::npos) continue;
      const std::string key = line.substr(0, eq);
      for (int i = 0; i < kGains3; i++) for (int f = 0; f < kFootings; f++)
         if (key == std::string(FootingName(f)) + "." + Info3(i).name) g.on[f][i] = std::atof(line.c_str() + eq + 1);
   }
   return g;
}
static void Save(const char* path, const Skill3& g)
{
   FILE* f = std::fopen(path, "w");
   for (int k = 0; k < kFootings; k++) for (int i = 0; i < kGains3; i++)
      std::fprintf(f, "%s.%s=%.17g\n", FootingName(k), Info3(i).name, g.on[k][i]);
   std::fclose(f);
}

static double gSpeed = 1.25, gLean = -99;
static double Cost(const Report3& r, double seconds)
{
   if (r.fell)
      return 2000 - 1000 * r.lasted / seconds - 20 * std::min(std::max(r.distance, 0.0), gSpeed * r.lasted) - 8 * std::min(r.steps, 20.0);
   const double metres = std::max(1.0, r.distance);
   return 100 * std::fabs(r.speed - gSpeed) + 60 * r.effort / metres + 2 * r.limits / metres + 4 * r.sway + 6 * r.roll + 60 * r.slide / metres
          + 40 * std::min(1.0, r.uneven) + 60 * r.facing + 15 * std::min(2.0, r.aside) + (gLean > -99 ? 8 * std::fabs(r.lean - gLean) : 0.0) + 200 * std::max(0.0, 1.0 - r.steps / (1.2 * r.lasted));
}

int main(int argc, char** argv)
{
   if (argc < 3) { std::puts("walktune3 search|report|poses|export FILE ..."); return 1; }
   const std::string what = argv[1];
   auto opt = [&](const char* name, const char* otherwise) {
      for (int i = 3; i + 1 < argc; i++) if (!std::strcmp(argv[i], name)) return (const char*)argv[i + 1];
      return otherwise;
   };
   const auto cases = Cases();
   if (what == "report_mixed")
   {
      const Skill3 g = std::string(argv[2]) == "builtin" ? Person3() : Load(argv[2]);
      static const char* kNames[9] = { "flat", "up 6 deg", "side 4 deg", "rolling 5cm", "kerbs 8cm", "rubble 6cm", "stairs 5cm", "stairs 10cm", "down 6 deg" };
      int okCount = 0;
      for (int k = 0; k < 9; k++)
      {
         int stood = 0;
         double lasted = 0.0;
         for (int s = 1; s <= 6; s++)
         {
            const Report3 r = RunMixed(g, k, 1.0, s, 12.0);
            if (!r.fell) stood++;
            lasted += r.lasted / 6.0;
         }
         okCount += stood;
         std::printf("%-14s %d/6 stood   mean %.2f s\n", kNames[k], stood, lasted);
      }
      std::printf("mixed total: %d / 54\n", okCount);
      return 0;
   }
   if (what == "report")
   {
      const Skill3 g = Load(argv[2]);
      for (const Case& c : cases)
      {
         const auto t = std::chrono::steady_clock::now();
         const Report3 r = Run3(g, c.ground, c.seconds, c.push, c.turn);
         const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
         std::printf("%-16s %s %5.1f s %5.2f m/s %3.0f steps slide %.1f mm/step sway %.1f roll %.1f aside %.2f m heading %.0f knee %.0f-%.0f effort %.2f/m %.0fx\n",
                     c.name, r.fell ? "FELL  " : "stands", r.lasted, r.speed, r.steps, 1000 * r.slide / std::max(1.0, r.steps), r.sway, r.roll, r.aside,
                     r.heading * 180 / M_PI, r.jointMin[1], r.jointMax[1], r.effort / std::max(1.0, r.distance), r.lasted / took);
      }
      return 0;
   }
   if (what == "export")
   {
      const Skill3 g = Load(argv[2]);
      FILE* f = std::fopen(argv[3], "w");
      std::fprintf(f, "// Written by tools/walker/tune3.cpp (walktune3 export). One row a kind of ground, in the order of Walker::Gain, then Walker::More.\n");
      for (int k = 0; k < kFootings; k++)
      {
         std::fprintf(f, "{{   // %s\n", FootingName(k));
         for (int i = 0; i < kGains3; i++) std::fprintf(f, "   %.17g,   // %s\n", g.on[k][i], Info3(i).name);
         std::fprintf(f, "}},\n");
      }
      std::fclose(f);
      return 0;
   }
   if (what == "styles")             // styles OUT.gen.h FILE SPEED MOOD, FILE SPEED MOOD...
   {
      FILE* f = std::fopen(argv[2], "w");
      std::fprintf(f, "// Written by tools/walker/tune3.cpp (walktune3 styles). Speed, mood, then the level-ground gains.\n");
      for (int a = 3; a + 2 < argc; a += 3)
      {
         const Skill3 g = Load(argv[a]);
         std::fprintf(f, "{ %s, %s, {{", argv[a + 1], argv[a + 2]);
         for (int i = 0; i < kGains3; i++) std::fprintf(f, "%s%.9g", i ? ", " : " ", g.on[kFlat][i]);
         std::fprintf(f, " }} },\n");
      }
      std::fclose(f);
      return 0;
   }
   if (what == "poses")
   {
      const Case& c = cases[argc > 3 ? std::atoi(argv[3]) : 0];
      Body3 b(Load(argv[2]), c.ground, c.push, c.turn);
      for (int i = 0; i < (int)(c.seconds / kStep) && !b.Fallen(); i++, b.Step())
      {
         if (i % 66) continue;
         const Pose3 p = b.Now();
         std::printf("%.3f %.4f %.4f %.4f %.4f %.4f %.4f", b.Time(), p.hips.x, p.hips.y, p.hips.z, p.turn[1], p.turn[4], p.turn[7]);
         for (int l = 0; l < 2; l++) for (const Vec3* v : { &p.hip[l], &p.knee[l], &p.ankle[l], &p.toe[l] }) std::printf(" %.4f %.4f %.4f", v->x, v->y, v->z);
         std::printf("\n");
      }
      return 0;
   }

   gSpeed = std::atof(opt("--speed", "1.25")), gLean = std::atof(opt("--lean", "-99"));
   const std::string goal = opt("--goal", "upright");
   const int footing = goal == "up" ? kUp : goal == "down" ? kDown : goal == "stairs" ? kStairs : kFlat;
   const int first = goal == "upright" ? kGains : 0;      // at first only the sideways numbers move
   const int rounds = std::atoi(opt("--rounds", "300")), threads = std::atoi(opt("--threads", "4")), many = std::atoi(opt("--many", "20"));
   Skill3 whole = Load(opt("--from", ""));
   if (goal == "mixed" && std::string(opt("--from", "")).empty())
      whole = Person3();
   if (footing != kFlat && std::atoi(opt("--copy", "0")))
      whole.on[footing] = whole.on[kFlat];
   Vec x0;
   for (int i = first; i < kGains3; i++) x0.push_back((whole.on[footing][i] - Info3(i).lo) / (Info3(i).hi - Info3(i).lo));
   auto gains = [&](const Vec& x, double* over) {
      Gains3 g = whole.on[footing];
      double o = 0;
      for (size_t i = 0; i < x.size(); i++)
      {
         const double c = std::min(1.0, std::max(0.0, x[i]));
         o += (x[i] - c) * (x[i] - c);
         g[first + i] = Info3(first + (int)i).lo + c * (Info3(first + (int)i).hi - Info3(first + (int)i).lo);
      }
      *over = o;
      return g;
   };
   Search search(x0, std::atof(opt("--step", "0.1")), many, std::atoi(opt("--seed", "1")));
   double hard = std::atof(opt("--hard", goal == "upright" ? "1" : "0.1")), best = 1e99;
   std::vector<char> stands(many);
   for (int round = 0; round < rounds; round++)
   {
      Vec top;
      const double got = search.Round([&](const Vec& x, int k) {
         double over, c = 0;
         Skill3 g = whole;
         const Gains3 tuned = gains(x, &over);
         if (goal == "mixed") g = Everywhere3(tuned);
         else g.on[footing] = tuned;
         const int parts = goal == "upright" ? 1 : goal == "mixed" ? 9 : 6;
         int stood = 0;
         for (int part = 0; part < parts; part++)
         {
            Ground land; Push3 push; Turn turn;
            const double way = part % 2 ? 1 : -1, share = hard * (part + 1) / parts;
            if (goal == "walk") push = { 4 + 0.27 * part, 0.1, part < 3 ? way * hard * 100 : 0, part < 3 ? 0 : way * hard * 100 };
            else if (goal == "turn")
            {
               if (part < 2) push = { 4.0 + 0.3 * part, 0.1, part ? 0 : hard * 100, part ? hard * 100 : 0 };
               else turn = { 3 + 0.2 * part, part < 4 ? 3.0 : 5.0, way * hard * Deg(part < 4 ? 90 : 180) };
            }
            else if (goal == "stairs") land.stepRise = 0.10 * share, land.steps = 30;
            else if (goal == "up" || goal == "down") land.slope = (goal == "up" ? 1 : -1) * share * kSteep;
            const Report3 r = goal == "mixed" ? RunMixed(g, part, hard, round * 31 + part + 1, 12.0) : Run3(g, land, 15, push, turn);
            c += Cost(r, goal == "mixed" ? 12 : 15), stood += !r.fell;
         }
         stands[k] = stood == parts;
         return c / parts + 500 * over;
      }, threads, top);
      if (got < best)
      {
         best = got;
         double over;
         Skill3 g = whole;
         const Gains3 tuned = gains(top, &over);
         if (goal == "mixed") g = Everywhere3(tuned);
         else g.on[footing] = tuned;
         Save(argv[2], g);
      }
      if (round % 10 == 0 || round == rounds - 1)
         std::printf("%4d  best %.1f  now %.1f  step %.4f  hard %.2f\n", round, best, got, search.Step(), hard), std::fflush(stdout);
      if (hard < 1 && std::count(stands.begin(), stands.end(), 1) * 2 >= many)
         hard = std::min(1.0, hard + 0.05), best = 1e99, search.Widen(0.012);
   }
   return 0;
}
