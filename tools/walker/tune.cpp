// Finds the walker's reflex gains by search, and reports how well a set walks.
//
//   clang++ -std=c++17 -O3 -Isrc tools/walker/tune.cpp src/core/Walker.cpp -o /tmp/walktune
//   walktune search OUT.txt [--from IN.txt] [--rounds 300] [--speed 1.25] [--seed 1] [--step 0.15] [--threads 4] [--footing flat|up|down|stairs]
//   walktune report IN.txt        the plan's ground cases, foot slide, joint ranges, speed of the simulator
//   walktune poses IN.txt CASE    a line per 1/30 s, for a picture
//   walktune export IN.txt src/core/WalkerSkill.gen.h    the gains the app ships
//
// The search is CMA-ES (Hansen, "The CMA Evolution Strategy: A Tutorial"), own code.
#include "core/Walker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace Walker;
using Vec = std::vector<double>;

struct Case { const char* name; Ground ground; Push push; double seconds; };
static std::vector<Case> Cases()
{
   std::vector<Case> c;
   c.push_back({ "flat", {}, {}, 30 });
   Ground up; up.slope = std::tan(10 * M_PI / 180);
   Ground down; down.slope = -up.slope;
   Ground stairs; stairs.stepRise = 0.10; stairs.stepRun = 0.35; stairs.steps = 8;
   c.push_back({ "up 10 deg", up, {}, 15 });
   c.push_back({ "down 10 deg", down, {}, 15 });
   c.push_back({ "stairs 10 cm", stairs, {}, 15 });
   c.push_back({ "push 100 N 0.1 s", {}, { 5.0, 0.1, 100.0 }, 15 });
   c.push_back({ "push back 100 N", {}, { 5.0, 0.1, -100.0 }, 15 });
   return c;
}

static double gSpeed = 1.25;
static constexpr int kParts = 8;
static constexpr double kTrial = 30.0;
static constexpr int kJudgeEvery = 10;      // rounds between counts of every ground the middle of the search stands on
static double Cost(const Report& r, double seconds)
{
   if (r.fell)
      return 2000.0 - 1000.0 * r.lasted / seconds - 20.0 * std::min(std::max(r.distance, 0.0), gSpeed * r.lasted) - 8.0 * std::min(r.steps, 20.0);
   const double metres = std::max(1.0, r.distance);
   double c = 100.0 * std::fabs(r.speed - gSpeed);
   c += 60.0 * r.effort / metres;
   c += 2.0 * r.limits / metres;
   c += 4.0 * r.sway;
   c += 60.0 * r.slide / metres;
   c += 40.0 * std::min(1.0, r.uneven);
   // Standing or shuffling is not walking.
   c += 200.0 * std::max(0.0, 1.0 - r.steps / (1.2 * r.lasted));
   return c;
}

static Skill Load(const char* path)
{
   Skill g = Everywhere(StartGains());
   std::ifstream in(path);
   std::string line;
   while (std::getline(in, line))
   {
      const size_t eq = line.find('=');
      if (eq == std::string::npos) continue;
      const std::string key = line.substr(0, eq);
      const double v = std::atof(line.c_str() + eq + 1);
      for (int i = 0; i < kGains; i++)
         for (int f = 0; f < kFootings; f++)
            if (key == Info(i).name || key == std::string(FootingName(f)) + "." + Info(i).name)
               g.on[f][i] = v;
   }
   return g;
}
static void Save(const char* path, const Skill& g)
{
   FILE* f = std::fopen(path, "w");
   for (int k = 0; k < kFootings; k++)
      for (int i = 0; i < kGains; i++)
         std::fprintf(f, "%s.%s=%.17g\n", FootingName(k), Info(i).name, g.on[k][i]);
   std::fclose(f);
}

static Gains FromUnit(const Vec& x, double* over)
{
   Gains g;
   double o = 0;
   for (int i = 0; i < kGains; i++)
   {
      const double c = std::min(1.0, std::max(0.0, x[i]));
      o += (x[i] - c) * (x[i] - c);
      g[i] = Info(i).lo + c * (Info(i).hi - Info(i).lo);
   }
   *over = o;
   return g;
}

// Eigenvectors of a symmetric matrix by Jacobi turns.
static void Eigen(std::vector<Vec> a, std::vector<Vec>& v, Vec& w)
{
   const int n = (int)a.size();
   v.assign(n, Vec(n, 0.0));
   for (int i = 0; i < n; i++) v[i][i] = 1;
   for (int sweep = 0; sweep < 30; sweep++)
   {
      double off = 0;
      for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) off += a[i][j] * a[i][j];
      if (off < 1e-22) break;
      for (int p = 0; p < n; p++) for (int q = p + 1; q < n; q++)
      {
         if (std::fabs(a[p][q]) < 1e-18) continue;
         const double t0 = (a[q][q] - a[p][p]) / (2 * a[p][q]);
         const double t = (t0 >= 0 ? 1 : -1) / (std::fabs(t0) + std::sqrt(t0 * t0 + 1)), c = 1 / std::sqrt(t * t + 1), s = t * c;
         for (int k = 0; k < n; k++) { const double x = a[k][p], y = a[k][q]; a[k][p] = c * x - s * y; a[k][q] = s * x + c * y; }
         for (int k = 0; k < n; k++) { const double x = a[p][k], y = a[q][k]; a[p][k] = c * x - s * y; a[q][k] = s * x + c * y; }
         for (int k = 0; k < n; k++) { const double x = v[k][p], y = v[k][q]; v[k][p] = c * x - s * y; v[k][q] = s * x + c * y; }
      }
   }
   w.resize(n);
   for (int i = 0; i < n; i++) w[i] = std::max(a[i][i], 1e-20);
}

// How many of a fixed, dense row of grounds (and pushes) a skill stands on for a minute, out of `of`.
static int Stands(const Skill& g, int footing, int threads, int& of)
{
   struct Try { Ground land; Push push; double seconds; };
   std::vector<Try> all;
   if (footing == kStairs)
      for (int c = 1; c <= 10; c++) for (int n : { 1, 3, 8, 20, 40 }) { Try t{ {}, {}, 60 }; t.land.stepRise = 0.01 * c; t.land.steps = n; all.push_back(t); }
   else if (footing != kFlat)
      for (int d = 1; d <= 20; d++) { Try t{ {}, {}, 60 }; t.land.slope = (footing == kUp ? 1 : -1) * std::tan(0.5 * d * M_PI / 180); all.push_back(t); }
   else
      for (int f = -150; f <= 150; f += 25) for (int k = 0; k < 6; k++) all.push_back({ {}, { 5 + k * 0.18, 0.1, (double)f }, 15 });
   std::atomic<int> next{ 0 }, stood{ 0 };
   auto work = [&] { for (int i; (i = next++) < (int)all.size();) stood += !Run(g, all[i].land, all[i].seconds, all[i].push).fell; };
   std::vector<std::thread> crew;
   for (int t = 1; t < threads; t++) crew.emplace_back(work);
   work();
   for (auto& t : crew) t.join();
   of = (int)all.size();
   return stood;
}

int main(int argc, char** argv)
{
   if (argc < 3) { std::puts("walktune search|report|poses|export FILE ..."); return 1; }
   const std::string what = argv[1];
   auto opt = [&](const char* name, const char* otherwise) {
      for (int i = 3; i + 1 < argc; i++) if (!std::strcmp(argv[i], name)) return (const char*)argv[i + 1];
      return otherwise;
   };
   int footing = 0;                         // the set being tuned
   for (int f = 0; f < kFootings; f++) if (!std::strcmp(opt("--footing", "flat"), FootingName(f))) footing = f;
   const auto cases = Cases();

   if (what == "report")
   {
      const Skill g = Load(argv[2]);
      for (const Case& c : cases)
      {
         const auto t = std::chrono::steady_clock::now();
         const Report r = Run(g, c.ground, c.seconds, c.push);
         const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
         const Report again = Run(g, c.ground, c.seconds, c.push);
         std::printf("%-18s %s %5.1f s  %5.2f m/s  %3.0f steps  slide %.1f mm/step  hip %.0f-%.0f knee %.0f-%.0f ankle %.0f-%.0f  sway %.1f  uneven %.0f%%  effort %.2f/m  %.0fx real time  %s\n",
                     c.name, r.fell ? "FELL  " : "stands", r.lasted, r.speed, r.steps, 1000 * r.slide / std::max(1.0, r.steps), r.jointMin[0], r.jointMax[0],
                     r.jointMin[1], r.jointMax[1], r.jointMin[2], r.jointMax[2], r.sway, 100 * r.uneven, r.effort / std::max(1.0, r.distance), r.lasted / took,
                     again.print == r.print ? "repeats exactly" : "DOES NOT REPEAT");
      }
      return 0;
   }
   if (what == "export")
   {
      const Skill g = Load(argv[2]);
      FILE* f = std::fopen(argv[3], "w");
      std::fprintf(f, "// Written by tools/walker/tune.cpp (walktune export). One row a kind of ground, in the order of Walker::Gain.\n");
      for (int k = 0; k < kFootings; k++)
      {
         std::fprintf(f, "{{   // %s\n", FootingName(k));
         for (int i = 0; i < kGains; i++)
            std::fprintf(f, "   %.17g,   // %s\n", g.on[k][i], Info(i).name);
         std::fprintf(f, "}},\n");
      }
      std::fclose(f);
      return 0;
   }
   if (what == "poses")
   {
      const Case& c = cases[argc > 3 ? std::atoi(argv[3]) : 0];
      Body b(Load(argv[2]), c.ground, c.push);
      for (int i = 0; i < (int)(c.seconds / kStep) && !b.Fallen(); i++)
      {
         if (i % 66 == 0)
         {
            const Pose p = b.Now();
            std::printf("%.4f %.4f %.4f %.4f", b.Time(), p.x, p.y, p.lean);
            for (auto& leg : p.leg) for (double a : leg) std::printf(" %.4f", a);
            for (auto& leg : p.active) for (double a : leg) std::printf(" %.3f", a);
            std::printf(" %.4f\n", c.ground.Height(p.x));
         }
         b.Step();
      }
      return 0;
   }

   gSpeed = std::atof(opt("--speed", "1.25"));
   const int rounds = std::atoi(opt("--rounds", "300")), threads = std::atoi(opt("--threads", "4"));
   std::mt19937_64 rng(std::atoi(opt("--seed", "1")));
   std::normal_distribution<double> bell;
   Skill whole = Load(opt("--from", ""));
   const Gains from = whole.on[footing];
   const int n = kGains, lambda = std::atoi(opt("--many", "24")), mu = lambda / 2;
   Vec weight(mu);
   for (int i = 0; i < mu; i++) weight[i] = std::log(mu + 0.5) - std::log(i + 1.0);
   const double sum = std::accumulate(weight.begin(), weight.end(), 0.0);
   double sq = 0;
   for (double& x : weight) x /= sum, sq += x * x;
   const double mueff = 1 / sq, cc = (4 + mueff / n) / (n + 4 + 2 * mueff / n), cs = (mueff + 2) / (n + mueff + 5);
   const double c1 = 2 / ((n + 1.3) * (n + 1.3) + mueff), cmu = std::min(1 - c1, 2 * (mueff - 2 + 1 / mueff) / ((n + 2.0) * (n + 2) + mueff));
   const double damps = 1 + 2 * std::max(0.0, std::sqrt((mueff - 1) / (n + 1)) - 1) + cs, chi = std::sqrt((double)n) * (1 - 1.0 / (4 * n) + 1.0 / (21.0 * n * n));
   Vec mean(n), pc(n, 0), ps(n, 0), w(n, 1);
   for (int i = 0; i < n; i++) mean[i] = (from[i] - Info(i).lo) / (Info(i).hi - Info(i).lo);
   std::vector<Vec> C(n, Vec(n, 0)), B(n, Vec(n, 0));
   for (int i = 0; i < n; i++) C[i][i] = B[i][i] = 1;
   double sigma = std::atof(opt("--step", "0.1")), best = 1e99;
   double hard = std::atof(opt("--hard", footing == kFlat ? "0" : "0.2"));
   int of = 0, most = Stands(whole, footing, threads, of);
   std::printf("starts standing on %d of %d\n", most, of), std::fflush(stdout);
   Save(argv[2], whole);
   for (int round = 0; round < rounds; round++)
   {
      // Other grounds every round, the same for all in it: a set cannot learn six heights by heart.
      double at[kParts], moment[kParts];
      int flight[kParts];
      std::uniform_real_distribution<double> any(0.0, 1.0);
      for (int part = 0; part < kParts; part++)
      {
         const int flights[] = { 1, 3, 8, 20, 40 };
         at[part] = hard * (part + any(rng)) / kParts, moment[part] = 5.0 + 1.1 * any(rng), flight[part] = flights[rng() % 5];
      }
      std::vector<Vec> xs(lambda, Vec(n)), ys(lambda, Vec(n));
      for (int k = 0; k < lambda; k++)
      {
         Vec z(n);
         for (double& v : z) v = bell(rng);
         for (int i = 0; i < n; i++)
         {
            double y = 0;
            for (int j = 0; j < n; j++) y += B[i][j] * std::sqrt(w[j]) * z[j];
            ys[k][i] = y;
            xs[k][i] = mean[i] + sigma * y;
         }
      }
      Vec cost(lambda);
      std::vector<char> stands(lambda);
      std::atomic<int> next{ 0 };
      auto work = [&] {
         for (int k; (k = next++) < lambda;)
         {
            double over;
            Skill g = whole;
            g.on[footing] = FromUnit(xs[k], &over);
            double c = 0;
            int stood = 0, ran = 0;
            // Flat ground is tuned with pushes at different moments of a step. The others are tuned
            // over their whole range, not at its end: in between, the walker mixes two sets.
            for (int part = 0; part < kParts; part++)
            {
               Ground land;
               Push push;
               const double share = at[part];
               if (footing == kFlat) push = { moment[part], 0.1, share * (part % 2 ? 150.0 : -150.0) };
               else if (footing == kStairs) land.stepRise = 0.10 * share, land.steps = flight[part];
               else land.slope = (footing == kUp ? 1 : -1) * share * std::tan(10 * M_PI / 180);
               const Report r = Run(g, land, kTrial, push);
               c += Cost(r, kTrial), ran++, stood += !r.fell;
            }
            c /= ran;
            stands[k] = stood == ran;
            cost[k] = c + 500.0 * over;
         }
      };
      std::vector<std::thread> crew;
      for (int t = 1; t < threads; t++) crew.emplace_back(work);
      work();
      for (auto& t : crew) t.join();
      std::vector<int> order(lambda);
      std::iota(order.begin(), order.end(), 0);
      std::sort(order.begin(), order.end(), [&](int a, int b) { return cost[a] < cost[b]; });
      best = std::min(best, cost[order[0]]);
      if (round % kJudgeEvery == kJudgeEvery - 1)
         for (const Vec& x : { mean, xs[order[0]] })
         {
            double over;
            Skill g = whole;
            g.on[footing] = FromUnit(x, &over);
            const int stood = Stands(g, footing, threads, of);
            if (stood > most)
            {
               most = stood, whole = g;
               Save(argv[2], whole);
               std::printf("%4d  stands on %d of %d\n", round, most, of), std::fflush(stdout);
            }
         }
      // Once half of them stay up the ground gets harder, up to the real thing.
      if (hard < 1.0 && std::count(stands.begin(), stands.end(), 1) * 2 >= lambda)
      {
         hard = std::min(1.0, hard + 0.05);
         best = 1e99;
         sigma = std::max(sigma, 0.012);
      }
      Vec yw(n, 0);
      for (int m = 0; m < mu; m++) for (int i = 0; i < n; i++) yw[i] += weight[m] * ys[order[m]][i];
      for (int i = 0; i < n; i++) mean[i] += sigma * yw[i];
      // ps in the turned, evened-out space: B D^-1 B^T yw.
      Vec turned(n, 0);
      for (int j = 0; j < n; j++)
      {
         double t = 0;
         for (int i = 0; i < n; i++) t += B[i][j] * yw[i];
         t /= std::sqrt(w[j]);
         for (int i = 0; i < n; i++) turned[i] += B[i][j] * t;
      }
      double len = 0;
      for (int i = 0; i < n; i++) { ps[i] = (1 - cs) * ps[i] + std::sqrt(cs * (2 - cs) * mueff) * turned[i]; len += ps[i] * ps[i]; }
      len = std::sqrt(len);
      const bool h = len / std::sqrt(1 - std::pow(1 - cs, 2.0 * (round + 1))) < (1.4 + 2.0 / (n + 1)) * chi;
      for (int i = 0; i < n; i++) pc[i] = (1 - cc) * pc[i] + (h ? std::sqrt(cc * (2 - cc) * mueff) * yw[i] : 0);
      for (int i = 0; i < n; i++) for (int j = 0; j < n; j++)
      {
         double rank = 0;
         for (int m = 0; m < mu; m++) rank += weight[m] * ys[order[m]][i] * ys[order[m]][j];
         C[i][j] = (1 - c1 - cmu) * C[i][j] + c1 * (pc[i] * pc[j] + (h ? 0 : cc * (2 - cc) * C[i][j])) + cmu * rank;
      }
      sigma = std::min(0.4, sigma * std::exp(cs / damps * (len / chi - 1)));
      if (round % 3 == 0) Eigen(C, B, w);
      if (round % 20 == 0 || round == rounds - 1) { std::printf("%4d  best %.1f  now %.1f  step %.4f  hard %.2f\n", round, best, cost[order[0]], sigma, hard); std::fflush(stdout); }
   }
   return 0;
}
