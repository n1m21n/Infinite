#include "ModalTracker.h"

#include <algorithm>
#include <cmath>

namespace
{
   // Closer than this (relative) the two eigenvalues are one for the ear and their vectors are arbitrary mixes, so the
   // previous mix is kept.
   constexpr double kSameLambda = 2e-3;

   // The rotation nearest to the k x k matrix O (its polar factor). False when O is too far from full rank.
   bool NearestRotation(const std::vector<double>& O, int k, std::vector<double>& R)
   {
      std::vector<double> G((size_t)k * k, 0.0), I((size_t)k * k, 0.0), w, V;
      for (int i = 0; i < k; i++)
      {
         I[(size_t)i * k + i] = 1.0;
         for (int j = 0; j < k; j++)
            for (int r = 0; r < k; r++)
               G[(size_t)i * k + j] += O[(size_t)r * k + i] * O[(size_t)r * k + j];
      }
      if (!MeshModalSolver::SmallEigen(G, I, k, w, V) || !(w[0] > 0.09))
         return false;
      std::vector<double> H((size_t)k * k, 0.0); // G^-1/2
      for (int i = 0; i < k; i++)
         for (int j = 0; j < k; j++)
            for (int e = 0; e < k; e++)
               H[(size_t)i * k + j] += V[(size_t)i * k + e] * V[(size_t)j * k + e] / std::sqrt(w[e]);
      R.assign((size_t)k * k, 0.0);
      for (int i = 0; i < k; i++)
         for (int j = 0; j < k; j++)
            for (int e = 0; e < k; e++)
               R[(size_t)i * k + j] += O[(size_t)i * k + e] * H[(size_t)e * k + j];
      return true;
   }
}

void ModalTracker::Reset(MeshModalSolver::Basis basis, const MeshModalSolver::Modes& first)
{
   Clear();
   if (!basis.valid || !first.valid)
      return;
   mBasis = std::move(basis);
   const int n = mBasis.solverVertices;
   mSlots = std::min(MeshModalSolver::kMaxSlots, mBasis.columns - mBasis.firstMode);
   if (mSlots < 1)
   {
      Clear();
      return;
   }
   mPrev.assign((size_t)mBasis.rawVertices * mSlots, 0.0);
   for (int s = 0; s < mSlots; s++)
   {
      const double* v = mBasis.vectors.data() + (size_t)(mBasis.firstMode + s) * n;
      for (int r = 0; r < mBasis.rawVertices; r++)
         mPrev[(size_t)s * mBasis.rawVertices + r] = v[mBasis.remap[r]];
   }
   mLambda.assign(mSlots, 0.0f);
   for (int s = 0; s < mSlots; s++)
      mLambda[s] = s < first.count ? first.lambda[s] : 0.0f;
}

void ModalTracker::Rebase(MeshModalSolver::Basis basis)
{
   if (!Valid() || !basis.valid || basis.rawVertices != mBasis.rawVertices)
      return;
   // The pick points stay the vertices they were: a fresh solve would choose them again, and the strike and pickup
   // would jump across the surface in the middle of a ring.
   std::copy(mBasis.pickVertex, mBasis.pickVertex + MeshModalSolver::kPickPoints, basis.pickVertex);
   mBasis = std::move(basis);
}

void ModalTracker::Clear()
{
   mBasis = MeshModalSolver::Basis();
   mSlots = 0;
   mPrev.clear();
   mLambda.clear();
}

bool ModalTracker::Update(const float* positions, MeshModalSolver::Modes& out)
{
   if (!Valid())
      return false;
   MeshModalSolver::Operator op;
   if (!MeshModalSolver::Assemble(mBasis, positions, op))
      return false;
   const int n = mBasis.solverVertices, m = mBasis.columns, raw = mBasis.rawVertices;
   const double* Phi = mBasis.vectors.data();

   // Project stiffness and mass onto the basis and solve the small problem.
   std::vector<double> A((size_t)m * m), B((size_t)m * m), Kp(n), Mp(n);
   for (int c = 0; c < m; c++)
   {
      const double* x = Phi + (size_t)c * n;
      for (int i = 0; i < n; i++)
      {
         double acc = 0.0;
         for (int k = op.rowStart[i]; k < op.rowStart[i + 1]; k++)
            acc += op.val[k] * x[op.col[k]];
         Kp[i] = acc;
         Mp[i] = op.mass[i] * x[i];
      }
      for (int c2 = 0; c2 <= c; c2++)
      {
         const double* y = Phi + (size_t)c2 * n;
         double a = 0.0, b = 0.0;
         for (int i = 0; i < n; i++)
         {
            a += y[i] * Kp[i];
            b += y[i] * Mp[i];
         }
         A[(size_t)c * m + c2] = A[(size_t)c2 * m + c] = a;
         B[(size_t)c * m + c2] = B[(size_t)c2 * m + c] = b;
      }
   }
   std::vector<double> lam, Y;
   if (!MeshModalSolver::SmallEigen(A, B, m, lam, Y))
      return false;

   // Drop the rigid modes, then form the remaining Ritz vectors over the vertices.
   const double zeroTol = 1e-5 * std::pow(3.14159265358979 / op.diameter, 2.0);
   int first = 0;
   while (first < m && lam[first] < zeroTol)
      first++;
   const int ritz = m - first;
   if (ritz < 1)
      return false;
   std::vector<double> V((size_t)n * ritz, 0.0);
   for (int c = 0; c < ritz; c++)
      for (int k = 0; k < m; k++)
      {
         const double coef = Y[(size_t)k * m + first + c];
         const double* x = Phi + (size_t)k * n;
         double* v = V.data() + (size_t)c * n;
         for (int i = 0; i < n; i++)
            v[i] += coef * x[i];
      }

   // Overlap of each previous slot with each new vector, on the new shape's mass.
   std::vector<int> count(n, 0);
   for (int r = 0; r < raw; r++)
      count[mBasis.remap[r]]++;
   std::vector<double> O((size_t)mSlots * ritz, 0.0), prev(n);
   for (int s = 0; s < mSlots; s++)
   {
      std::fill(prev.begin(), prev.end(), 0.0);
      for (int r = 0; r < raw; r++)
         prev[mBasis.remap[r]] += mPrev[(size_t)s * raw + r];
      double norm = 0.0;
      for (int i = 0; i < n; i++)
      {
         prev[i] *= op.mass[i] / std::max(count[i], 1);
         norm += prev[i] * prev[i] / op.mass[i];
      }
      const double inv = norm > 1e-30 ? 1.0 / std::sqrt(norm) : 0.0;
      for (int c = 0; c < ritz; c++)
      {
         const double* v = V.data() + (size_t)c * n;
         double d = 0.0;
         for (int i = 0; i < n; i++)
            d += prev[i] * v[i];
         O[(size_t)s * ritz + c] = d * inv;
      }
   }

   // Pair by largest overlap, not by order.
   std::vector<int> match(mSlots, -1);
   std::vector<char> used(ritz, 0);
   for (int round = 0; round < std::min(mSlots, ritz); round++)
   {
      double best = -1.0;
      int bs = -1, bc = -1;
      for (int s = 0; s < mSlots; s++)
         if (match[s] < 0)
            for (int c = 0; c < ritz; c++)
               if (!used[c] && std::fabs(O[(size_t)s * ritz + c]) > best)
               {
                  best = std::fabs(O[(size_t)s * ritz + c]);
                  bs = s;
                  bc = c;
               }
      if (bs < 0)
         break;
      match[bs] = bc;
      used[bc] = 1;
   }

   // Each slot's new vector: its match with the sign of the overlap.
   std::vector<double> W((size_t)n * mSlots, 0.0);
   for (int s = 0; s < mSlots; s++)
   {
      if (match[s] < 0)
         continue;
      const double sign = O[(size_t)s * ritz + match[s]] < 0.0 ? -1.0 : 1.0;
      for (int i = 0; i < n; i++)
         W[(size_t)s * n + i] = sign * V[(size_t)match[s] * n + i];
   }

   // Where several share one eigenvalue (a sphere, a square), turn the new set back onto the old one.
   std::vector<int> bySlotLambda;
   for (int s = 0; s < mSlots; s++)
      if (match[s] >= 0)
         bySlotLambda.push_back(s);
   std::sort(bySlotLambda.begin(), bySlotLambda.end(), [&](int a, int b) { return match[a] < match[b]; });
   for (size_t i = 0; i < bySlotLambda.size();)
   {
      size_t j = i + 1;
      while (j < bySlotLambda.size() &&
             lam[first + match[bySlotLambda[j]]] - lam[first + match[bySlotLambda[j - 1]]] <=
                kSameLambda * lam[first + match[bySlotLambda[j]]])
         j++;
      const int k = (int)(j - i);
      if (k > 1)
      {
         std::vector<double> Oc((size_t)k * k), R;
         for (int a = 0; a < k; a++)
            for (int b = 0; b < k; b++)
               Oc[(size_t)a * k + b] = O[(size_t)bySlotLambda[i + a] * ritz + match[bySlotLambda[i + b]]];
         if (NearestRotation(Oc, k, R))
            for (int a = 0; a < k; a++)
            {
               double* dst = W.data() + (size_t)bySlotLambda[i + a] * n;
               std::fill(dst, dst + n, 0.0);
               for (int b = 0; b < k; b++)
               {
                  const double* v = V.data() + (size_t)match[bySlotLambda[i + b]] * n;
                  for (int q = 0; q < n; q++)
                     dst[q] += R[(size_t)a * k + b] * v[q];
               }
            }
      }
      i = j;
   }

   double totalMass = 0.0;
   for (int i = 0; i < n; i++)
      totalMass += op.mass[i];
   MeshModalSolver::Modes res;
   res.count = mSlots;
   res.weldedVertices = res.solverVertices = n;
   for (int s = 0; s < mSlots; s++)
   {
      if (match[s] >= 0)
      {
         mLambda[s] = (float)lam[first + match[s]];
         const double* w = W.data() + (size_t)s * n;
         for (int r = 0; r < raw; r++)
            mPrev[(size_t)s * raw + r] = w[mBasis.remap[r]];
         for (int k = 0; k < MeshModalSolver::kPickPoints; k++)
            res.shape[s][k] = (float)(w[mBasis.remap[mBasis.pickVertex[k]]] * std::sqrt(totalMass));
      }
      res.lambda[s] = mLambda[s];
   }
   res.valid = true;
   out = res;
   return true;
}
