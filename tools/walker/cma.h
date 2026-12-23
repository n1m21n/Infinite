#pragma once

// CMA-ES over numbers from 0 to 1 (Hansen, "The CMA Evolution Strategy: A Tutorial"), own code.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

class Search
{
public:
   using Vec = std::vector<double>;
   Search(const Vec& from, double step, int many, unsigned seed) : n((int)from.size()), lambda(many), mu(many / 2), mean(from), sigma(step), rng(seed),
      weight(mu), pc(n, 0), ps(n, 0), w(n, 1), C(n, Vec(n, 0)), B(n, Vec(n, 0))
   {
      for (int i = 0; i < mu; i++) weight[i] = std::log(mu + 0.5) - std::log(i + 1.0);
      const double sum = std::accumulate(weight.begin(), weight.end(), 0.0);
      double sq = 0;
      for (double& x : weight) x /= sum, sq += x * x;
      mueff = 1 / sq;
      for (int i = 0; i < n; i++) C[i][i] = B[i][i] = 1;
   }

   // One round: tries `many` sets on `threads` threads, moves towards the better half. Returns the best of the round.
   double Round(const std::function<double(const Vec&, int)>& cost, int threads, Vec& bestOfRound)
   {
      std::vector<Vec> xs(lambda, Vec(n)), ys(lambda, Vec(n));
      for (int k = 0; k < lambda; k++)
      {
         Vec z(n);
         for (double& v : z) v = bell(rng) ;
         for (int i = 0; i < n; i++)
         {
            double y = 0;
            for (int j = 0; j < n; j++) y += B[i][j] * std::sqrt(w[j]) * z[j];
            ys[k][i] = y, xs[k][i] = mean[i] + sigma * y;
         }
      }
      Vec got(lambda);
      std::atomic<int> next{ 0 };
      auto work = [&] { for (int k; (k = next++) < lambda;) got[k] = cost(xs[k], k); };
      std::vector<std::thread> crew;
      for (int t = 1; t < threads; t++) crew.emplace_back(work);
      work();
      for (auto& t : crew) t.join();
      std::vector<int> order(lambda);
      std::iota(order.begin(), order.end(), 0);
      std::sort(order.begin(), order.end(), [&](int a, int b) { return got[a] < got[b]; });
      bestOfRound = xs[order[0]];

      const double cc = (4 + mueff / n) / (n + 4 + 2 * mueff / n), cs = (mueff + 2) / (n + mueff + 5);
      const double c1 = 2 / ((n + 1.3) * (n + 1.3) + mueff), cmu = std::min(1 - c1, 2 * (mueff - 2 + 1 / mueff) / ((n + 2.0) * (n + 2) + mueff));
      const double damps = 1 + 2 * std::max(0.0, std::sqrt((mueff - 1) / (n + 1)) - 1) + cs, chi = std::sqrt((double)n) * (1 - 1.0 / (4 * n) + 1.0 / (21.0 * n * n));
      Vec yw(n, 0), turned(n, 0);
      for (int m = 0; m < mu; m++) for (int i = 0; i < n; i++) yw[i] += weight[m] * ys[order[m]][i];
      for (int i = 0; i < n; i++) mean[i] += sigma * yw[i];
      for (int j = 0; j < n; j++)
      {
         double t = 0;
         for (int i = 0; i < n; i++) t += B[i][j] * yw[i];
         t /= std::sqrt(w[j]);
         for (int i = 0; i < n; i++) turned[i] += B[i][j] * t;
      }
      double len = 0;
      for (int i = 0; i < n; i++) ps[i] = (1 - cs) * ps[i] + std::sqrt(cs * (2 - cs) * mueff) * turned[i], len += ps[i] * ps[i];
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
      if (round % 3 == 0) Eigen();
      round++;
      return got[order[0]];
   }
   double Step() const { return sigma; }
   void Widen(double least) { sigma = std::max(sigma, least); }

private:
   void Eigen()
   {
      std::vector<Vec> a = C;
      for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) B[i][j] = i == j;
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
            for (int k = 0; k < n; k++) { const double x = B[k][p], y = B[k][q]; B[k][p] = c * x - s * y; B[k][q] = s * x + c * y; }
         }
      }
      for (int i = 0; i < n; i++) w[i] = std::max(a[i][i], 1e-20);
   }

   int n, lambda, mu, round = 0;
   Vec mean;
   double sigma, mueff = 1;
   std::mt19937_64 rng;
   std::normal_distribution<double> bell;
   Vec weight, pc, ps, w;
   std::vector<Vec> C, B;
};
