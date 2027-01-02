#include "Tree.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace
{
   constexpr float kPi = 3.14159265f;
   constexpr float kGolden = 2.39996323f;   // the angle leaves turn by from one to the next

   struct V3 { float x, y, z; };
   V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
   V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
   V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
   float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
   V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
   V3 Unit(V3 a)
   {
      const float l = std::sqrt(Dot(a, a));
      return l > 1e-9f ? a * (1.0f / l) : V3{ 0.0f, 1.0f, 0.0f };
   }
   V3 Beside(V3 d) { return Unit(Cross(d, std::fabs(d.y) < 0.9f ? V3{ 0, 1, 0 } : V3{ 1, 0, 0 })); }
   V3 Turned(V3 v, V3 axis, float a)
   {
      const float c = std::cos(a), s = std::sin(a);
      return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1.0f - c));
   }

   struct Dice
   {
      uint64_t s;
      explicit Dice(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x1234567ull) {}
      float Roll()   // 0..1
      {
         uint64_t z = (s += 0x9E3779B97F4A7C15ull);
         z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
         z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
         return (float)((z ^ (z >> 31)) >> 40) / 16777216.0f;
      }
      float Swing() { return Roll() * 2.0f - 1.0f; }
      V3 Ball()
      {
         for (;;)
         {
            const V3 v = { Swing(), Swing(), Swing() };
            if (Dot(v, v) <= 1.0f)
               return v;
         }
      }
   };

   // What makes a species itself.
   struct Kind
   {
      float width;       // crown radius as a share of the height
      float leader;      // how far up the trunk runs before it dissolves into limbs
      float up, sag;     // pull toward the light, and of weight on long limbs
      float trunk;       // trunk radius as a share of the height
      float leaf;        // metres
      float slim;        // leaf width over length
      int count;         // leaves on a full tree
      float hang;        // how much leaves droop
   };
   constexpr Kind kKinds[Tree::kSpeciesCount] = {
      { 0.46f, 0.42f, 0.10f, 0.00f, 0.030f, 0.17f, 0.52f, 14000, 0.25f },
      { 0.21f, 1.00f, 0.00f, 0.00f, 0.014f, 0.13f, 0.045f, 52000, 0.00f },
      { 0.22f, 0.90f, 0.62f, 0.42f, 0.012f, 0.10f, 0.68f, 17000, 0.65f },
   };

   V3 At(const Tree::Joint& j) { return { j.p[0], j.p[1], j.p[2] }; }

   int Add(std::vector<Tree::Joint>& joints, V3 p, int parent)
   {
      Tree::Joint j;
      j.p[0] = p.x, j.p[1] = p.y, j.p[2] = p.z;
      j.parent = parent;
      joints.push_back(j);
      return (int)joints.size() - 1;
   }

   // Crown radius, 0..1, at a share of the crown's own height.
   float Outline(int species, float t)
   {
      if (t <= 0.0f || t >= 1.0f)
         return 0.0f;
      if (species == Tree::kBirch)
         return std::pow(std::sin(kPi * std::pow(t, 0.62f)), 0.8f);
      return std::pow(std::sin(kPi * std::pow(t, 0.80f)), 0.55f);
   }

   // Branches grow toward the free space around them; a spot that has been
   // reached pulls no more.
   void Reach(const Tree::Settings& s, const Kind& k, Dice& dice, std::vector<Tree::Joint>& joints)
   {
      const float h = s.height, base = h * s.bare, wide = h * k.width * s.spread;
      const float fine = std::clamp(s.density, 0.0f, 1.0f);
      // Slim crowns need finer wood to look as full.
      const float step = h * (0.026f - 0.012f * fine) * std::clamp(k.width / 0.40f, 0.62f, 1.0f), reach = step * 7.0f, kill = step * 1.9f;
      const int wanted = (int)(1400 + 5200 * fine);

      // Lumps in the crown, so that it is not a lathe-turned egg.
      V3 lump[7];
      for (V3& l : lump)
         l = Unit(dice.Ball());
      std::vector<V3> spots;
      spots.reserve(wanted);
      for (int tries = 0; (int)spots.size() < wanted && tries < wanted * 40; tries++)
      {
         const float t = dice.Roll(), a = dice.Roll() * 2.0f * kPi, r = std::sqrt(dice.Roll());
         const float ca = std::cos(a), sa = std::sin(a);
         const V3 dir = Unit({ ca, (t - 0.5f) * 1.6f, sa });
         float bulge = 0.0f;
         for (const V3& l : lump)
            bulge = std::max(bulge, Dot(dir, l));
         const float edge = Outline(s.species, t) * (0.62f + 0.38f * bulge * bulge * bulge);
         // Free space is worth more near the light: the shell fills first.
         if (r > edge || dice.Roll() > 0.25f + 0.75f * r / std::max(edge, 1e-3f))
            continue;
         spots.push_back({ ca * r * wide, base + t * (h - base), sa * r * wide });
      }

      const float cell = reach;
      const float invCell = 1.0f / cell;
      const float kill2 = kill * kill;
      const int nx = (int)(2.0f * wide / cell) + 3, ny = (int)(h / cell) + 3;
      const size_t nCells = (size_t)nx * (size_t)nx * (size_t)ny;
      const int nSpots = (int)spots.size();
      auto Cell = [&](float v, float from, int n) { return std::clamp((int)std::floor((v - from) * invCell) + 1, 0, n - 1); };

      // Flat CSR spatial grid (zero per-cell heap allocations).
      std::vector<int> cellStart(nCells + 1, 0);
      std::vector<int> spotCell(nSpots);
      for (int i = 0; i < nSpots; i++)
      {
         const size_t c = ((size_t)Cell(spots[i].y, 0.0f, ny) * nx + Cell(spots[i].z, -wide, nx)) * nx + Cell(spots[i].x, -wide, nx);
         spotCell[i] = (int)c;
         cellStart[c + 1]++;
      }
      for (size_t c = 0; c < nCells; c++)
         cellStart[c + 1] += cellStart[c];
      std::vector<int> cellSpots(nSpots);
      std::vector<int> cursor(cellStart.begin(), cellStart.end() - 1);
      for (int i = 0; i < nSpots; i++)
         cellSpots[cursor[spotCell[i]]++] = i;

      std::vector<int> nearest(nSpots, -1);
      std::vector<float> best(nSpots, reach * reach);
      std::vector<char> gone(nSpots, 0);
      const V3* spotPtr = spots.data();
      const int* cellStartPtr = cellStart.data();
      const int* cellSpotsPtr = cellSpots.data();
      int* nearestPtr = nearest.data();
      float* bestPtr = best.data();
      char* gonePtr = gone.data();

      auto Sense = [&](int j) {
         const V3 p = At(joints[j]);
         const int cx = Cell(p.x, -wide, nx), cy = Cell(p.y, 0.0f, ny), cz = Cell(p.z, -wide, nx);
         const int y0 = std::max(cy - 1, 0), y1 = std::min(cy + 1, ny - 1);
         const int z0 = std::max(cz - 1, 0), z1 = std::min(cz + 1, nx - 1);
         const int x0 = std::max(cx - 1, 0), x1 = std::min(cx + 1, nx - 1);
         for (int y = y0; y <= y1; y++)
            for (int z = z0; z <= z1; z++)
            {
               const size_t row = ((size_t)y * nx + z) * nx;
               const int bIdx = cellStartPtr[row + x0];
               const int eIdx = cellStartPtr[row + x1 + 1];
               for (int idx = bIdx; idx < eIdx; idx++)
               {
                  const int i = cellSpotsPtr[idx];
                  if (gonePtr[i])
                     continue;
                  const V3 d = spotPtr[i] - p;
                  const float d2 = Dot(d, d);
                  if (d2 < bestPtr[i])
                     bestPtr[i] = d2, nearestPtr[i] = j;
                  if (d2 < kill2)
                     gonePtr[i] = 1;
               }
            }
      };

      // The trunk, up to where the limbs take over.
      joints.reserve((size_t)nSpots);
      V3 p = { 0, 0, 0 }, dir = { 0, 1, 0 };
      int last = Add(joints, p, -1);
      while (p.y < base + (h - base) * k.leader)
      {
         dir = Unit(dir + dice.Ball() * (0.22f * s.gnarl) + V3{ -p.x, 0, -p.z } * (0.25f / h) + V3{ 0, 0.12f, 0 });
         p = p + dir * step;
         last = Add(joints, p, last);
      }
      for (int j = 0; j < (int)joints.size(); j++)
         if (joints[j].p[1] > base * 0.9f)
            Sense(j);

      std::vector<V3> pull(joints.size());
      std::vector<int> pulls(joints.size()), kids(joints.size(), 1);
      std::vector<int> busy;
      busy.reserve(256);
      // Compact ascending list of live spots so attraction order is bit-exact.
      std::vector<int> live(nSpots);
      for (int i = 0; i < nSpots; i++)
         live[i] = i;

      for (int round = 0; round < 260; round++)
      {
         busy.clear();
         size_t kept = 0;
         for (size_t li = 0; li < live.size(); li++)
         {
            const int i = live[li];
            if (gonePtr[i])
               continue;
            live[kept++] = i;
            const int j = nearestPtr[i];
            if (j < 0)
               continue;
            if (pulls[j]++ == 0)
               busy.push_back(j), pull[j] = { 0, 0, 0 };
            pull[j] = pull[j] + Unit(spotPtr[i] - At(joints[j]));
         }
         live.resize(kept);
         if (busy.empty())
            break;
         const int before = (int)joints.size();
         for (int j : busy)
         {
            const V3 from = At(joints[j]);
            const V3 was = joints[j].parent >= 0 ? Unit(from - At(joints[joints[j].parent])) : V3{ 0, 1, 0 };
            const float out = std::sqrt(from.x * from.x + from.z * from.z) / std::max(wide, 1e-3f);
            const V3 go = Unit(Unit(pull[j]) + was * 0.45f + dice.Ball() * (0.9f * s.gnarl) + V3{ 0, k.up - k.sag * 3.0f * out, 0 });
            pulls[j] = 0;
            // Two spots pulling opposite ways would hold a tip still for ever.
            if (kids[j] >= 3)
            {
               for (int i : live)
                  if (nearestPtr[i] == j)
                     gonePtr[i] = 1;
               continue;
            }
            kids[j]++;
            Add(joints, from + go * step, j);
         }
         pull.resize(joints.size()), pulls.resize(joints.size(), 0), kids.resize(joints.size(), 0);
         for (int j = before; j < (int)joints.size(); j++)
            Sense(j);
         if (joints.size() > 60000)
            break;
      }
   }

   // One stem to the top and a ring of branches for every year.
   void Whorls(const Tree::Settings& s, const Kind& k, Dice& dice, std::vector<Tree::Joint>& joints)
   {
      const float h = s.height, fine = std::clamp(s.density, 0.0f, 1.0f);
      const int rows = 72;
      std::vector<int> stem;
      V3 p = { 0, 0, 0 };
      int last = Add(joints, p, -1);
      stem.push_back(last);
      const float leanX = dice.Swing() * 0.02f * s.gnarl * h, leanZ = dice.Swing() * 0.02f * s.gnarl * h;
      for (int i = 1; i <= rows; i++)
      {
         const float t = (float)i / rows;
         last = Add(joints, { leanX * std::sin(t * 3.0f), t * h, leanZ * std::sin(t * 2.3f) }, last);
         stem.push_back(last);
      }
      const float gap = 0.050f - 0.022f * fine;
      float turn = dice.Roll() * kPi;
      for (float t = std::max(s.bare, 0.04f); t < 0.975f; t += gap * (1.0f - 0.45f * t) * (0.8f + 0.4f * dice.Roll()))
      {
         const float up = (t - s.bare) / std::max(1.0f - s.bare, 1e-3f);
         const int around = 4 + (int)(dice.Roll() * 2.99f);
         turn += 0.6f + dice.Roll();
         for (int b = 0; b < around; b++)
         {
            const float a = turn + 2.0f * kPi * (b + 0.35f * dice.Swing()) / around;
            const float full = h * k.width * s.spread * (0.012f + std::pow(1.0f - up, 0.95f)) * std::min(1.0f, 0.62f + 2.6f * up);
            const float length = full * (0.72f + 0.36f * dice.Roll());
            const float rise = -0.30f + 0.95f * up * up + 0.15f * dice.Swing();
            V3 dir = Unit({ std::cos(a), rise, std::sin(a) });
            const int steps = std::max(4, (int)(length / (h * 0.016f)));
            const float step = length / steps;
            const float at = std::clamp(t + 0.006f * dice.Swing(), 0.0f, 1.0f) * rows;
            int on = stem[(int)at];
            V3 q = At(joints[on]);
            for (int i = 1; i <= steps; i++)
            {
               const float along = (float)i / steps;
               dir = Unit(dir + V3{ 0, 0.085f * along, 0 } + dice.Ball() * (0.22f * s.gnarl));
               q = q + dir * step;
               on = Add(joints, q, on);
               if (along < 0.18f || i == steps)
                  continue;
               const V3 flat = Unit(Cross(dir, { 0, 1, 0 }));
               for (int side = -1; side <= 1; side += 2)
               {
                  if (dice.Roll() > 0.45f + 0.5f * fine)
                     continue;
                  const float twig = length * 0.34f * (1.08f - along) * (0.7f + 0.6f * dice.Roll()) + h * 0.008f;
                  V3 d = Unit(dir * 0.75f + flat * (float)side + V3{ 0, -0.10f + 0.12f * dice.Swing(), 0 });
                  const int bits = std::max(2, (int)(twig / (h * 0.014f)));
                  V3 e = q;
                  int tip = on;
                  for (int n = 0; n < bits; n++)
                  {
                     d = Unit(d + dir * 0.10f + V3{ 0, 0.05f, 0 } + dice.Ball() * (0.2f * s.gnarl));
                     e = e + d * (twig / bits);
                     tip = Add(joints, e, tip);
                  }
               }
            }
         }
      }
   }

   // Every branch carries what grows from it: r^n is the sum over its children.
   void Thicken(std::vector<Tree::Joint>& joints, float trunk, float tip)
   {
      constexpr float kPipe = 2.3f;
      std::vector<float> load(joints.size(), 0.0f);
      const float least = std::pow(tip, kPipe);
      for (int j = (int)joints.size() - 1; j >= 0; j--)
      {
         load[j] = std::max(load[j], least);
         const int up = joints[j].parent;
         if (up < 0)
            continue;
         load[up] += load[j];
         if (joints[up].main < 0 || load[j] >= load[joints[up].main])
            joints[up].main = j;
      }
      // Bent so that the foot comes out as thick as the species has it.
      const float foot = std::pow(load[0], 1.0f / kPipe);
      const float bend = foot > tip * 1.01f ? std::log(std::max(trunk / tip, 1.01f)) / std::log(foot / tip) : 1.0f;
      for (size_t j = 0; j < joints.size(); j++)
         joints[j].r = tip * std::pow(std::pow(load[j], 1.0f / kPipe) / tip, bend);
   }

   // A stem that runs to the top narrows evenly on the way.
   void Taper(std::vector<Tree::Joint>& joints, float height, float tip)
   {
      const float foot = joints[0].r;
      for (int j = 0; j >= 0; j = joints[j].main)
         joints[j].r = std::min(joints[j].r, std::max(tip, foot * (1.0f - 0.97f * joints[j].p[1] / height)));
      for (size_t j = 1; j < joints.size(); j++)
         joints[j].r = std::min(joints[j].r, joints[joints[j].parent].r);
   }

   void Smooth(std::vector<Tree::Joint>& joints)
   {
      std::vector<V3> next(joints.size());
      for (int pass = 0; pass < 2; pass++)
      {
         for (size_t j = 0; j < joints.size(); j++)
         {
            const Tree::Joint& me = joints[j];
            next[j] = me.parent < 0 || me.main < 0 ? At(me) : At(me) * 0.5f + (At(joints[me.parent]) + At(joints[me.main])) * 0.25f;
         }
         for (size_t j = 0; j < joints.size(); j++)
            joints[j].p[0] = next[j].x, joints[j].p[1] = next[j].y, joints[j].p[2] = next[j].z;
      }
   }

   void Put(Mesh& m, V3 p, V3 n, float u, float v, float shade)
   {
      Vertex a;
      a.px = p.x, a.py = p.y, a.pz = p.z;
      a.nx = n.x, a.ny = n.y, a.nz = n.z;
      a.u = u, a.v = v;
      m.vertices.push_back(a);
      for (int c = 0; c < 3; c++)
         m.vertexColor.push_back(shade);
   }

   // `most` sides at the thickest, nothing thinner than `thinnest`, and only
   // every `stride`-th joint along a branch.
   void Skin(const Tree::Settings& s, Dice& dice, const std::vector<Tree::Joint>& joints, Mesh& m, int most, float thinnest = 0.0f,
             size_t stride = 1)
   {
      const float foot = joints[0].r;
      const size_t estV = joints.size() * (size_t)std::max(4, most + 1) / std::max<size_t>(1, stride);
      m.vertices.reserve(m.vertices.size() + estV);
      m.vertexColor.reserve(m.vertexColor.size() + estV * 3);
      m.indices.reserve(m.indices.size() + estV * 6);

      std::vector<int> run;
      std::vector<float> ringCos, ringSin, rootWave;
      int cachedSides = -1;

      for (int start = 0; start < (int)joints.size(); start++)
      {
         const int up = joints[start].parent;
         if (up >= 0 && joints[up].main == start)
            continue;   // part of a branch already
         run.clear();
         if (up >= 0)
            run.push_back(up);
         for (int j = start; j >= 0; j = joints[j].main)
            run.push_back(j);
         if (run.size() < 2)
            continue;
         const float own = joints[start].r;
         const int sides = std::clamp((int)std::lround(most * std::pow(own / foot, 0.45f)), 3, std::max(3, most));
         const float round = std::max(1.0f, std::round(own / foot * 6.0f));
         const float shade = 0.92f + 0.16f * dice.Roll();
         V3 side = {}, was = {};
         float along = dice.Roll();
         if (own < thinnest)
            continue;
         if (stride > 1)
         {
            size_t kept = 1;
            for (size_t i = 1; i < run.size(); i++)
               if (i % stride == 0 || i + 1 == run.size())
                  run[kept++] = run[i];
            run.resize(kept);
         }
         if (sides != cachedSides)
         {
            cachedSides = sides;
            ringCos.resize((size_t)sides + 1);
            ringSin.resize((size_t)sides + 1);
            rootWave.resize((size_t)sides + 1);
            for (int k = 0; k <= sides; k++)
            {
               const float a = 2.0f * kPi * k / sides;
               ringCos[k] = std::cos(a);
               ringSin[k] = std::sin(a);
               rootWave[k] = 0.55f + 0.30f * std::sin(a * 5.0f + s.seed);
            }
         }
         const unsigned int first = (unsigned int)m.vertices.size();
         const float circ = 2.0f * kPi * std::max(own, 1e-4f);
         for (size_t i = 0; i < run.size(); i++)
         {
            const V3 p = At(joints[run[i]]);
            const V3 dir = Unit(At(joints[run[std::min(i + 1, run.size() - 1)]]) - At(joints[run[i > 0 ? i - 1 : 0]]));
            if (i == 0)
               side = Beside(dir);
            else
            {
               const V3 step = p - was;
               along += std::sqrt(Dot(step, step)) / circ * round;
               side = Unit(side - dir * Dot(side, dir));
            }
            was = p;
            const V3 over = Cross(dir, side);
            float r = i == 0 && up >= 0 ? own : joints[run[i]].r;
            const float flare = up < 0 ? std::exp(-p.y / (foot * 2.2f)) : 0.0f;
            if (i + 1 == run.size())
               r *= 0.35f;
            for (int k = 0; k <= sides; k++)
            {
               const V3 n = side * ringCos[k] + over * ringSin[k];
               const float root = 1.0f + flare * rootWave[k];
               Put(m, p + n * (r * root), n, round * k / sides, along, shade);
            }
         }
         const unsigned int ring = (unsigned int)sides + 1;
         for (unsigned int i = 0; i + 1 < run.size(); i++)
            for (unsigned int k = 0; k < (unsigned int)sides; k++)
            {
               const unsigned int a = first + i * ring + k, b = a + 1, c = a + ring, d = c + 1;
               const unsigned int idx[6] = { a, b, c, b, d, c };
               m.indices.insert(m.indices.end(), idx, idx + 6);
            }
      }
   }

   constexpr float kFoldGrow = 1.2f;   // see Thin

   // Leaves have a real outline, folded along the rib. A ray that meets one
   // needs no picture to know whether it hit.
   int Leaf(const Tree::Settings& s, const Kind& k, Dice& dice, const std::vector<Tree::Joint>& joints, Mesh& m)
   {
      const float thin = joints[0].r * (s.species == Tree::kPine ? 0.16f : 0.13f);
      std::vector<int> bears;
      for (int j = 1; j < (int)joints.size(); j++)
         if (joints[j].r < thin && joints[j].parent >= 0)
            bears.push_back(j);
      if (bears.empty() || s.leaves <= 0.0f)
         return 0;
      const float scale = s.height / 8.0f, size = k.leaf * s.leafSize * std::pow(scale, 0.35f);
      const float each = k.count * s.leaves / bears.size();
      const size_t estLeaves = (size_t)std::ceil(k.count * s.leaves) + 64;
      const size_t vPerLeaf = (s.species == Tree::kPine) ? 3 : 6;
      const size_t iPerLeaf = (s.species == Tree::kPine) ? 3 : 12;
      m.vertices.reserve(m.vertices.size() + estLeaves * vPerLeaf);
      m.vertexColor.reserve(m.vertexColor.size() + estLeaves * vPerLeaf * 3);
      m.indices.reserve(m.indices.size() + estLeaves * iPerLeaf);
      float owed = 0.0f, turn = 0.0f;
      int count = 0;
      for (int j : bears)
      {
         const V3 b = At(joints[j]), a = At(joints[joints[j].parent]), ba = b - a, dir = Unit(ba), side = Beside(dir);
         for (owed += each; owed >= 1.0f; owed -= 1.0f, count++)
         {
            turn += kGolden + 0.5f * dice.Swing();
            const V3 out = Turned(side, dir, turn);
            const V3 at = a + ba * dice.Roll();
            const float shade = 0.72f + 0.5f * dice.Roll();
            const unsigned int v = (unsigned int)m.vertices.size();
            if (s.species == Tree::kPine)
            {
               const float l = size * (0.7f + 0.5f * dice.Roll()), w = l * k.slim;
               const V3 go = Unit(out + dir * 0.85f), across = Unit(Cross(go, dice.Ball() + dir * 0.01f)), n = Unit(Cross(across, go));
               Put(m, at - across * w, n, 0.0f, 0.0f, shade);
               Put(m, at + across * w, n, 1.0f, 0.0f, shade);
               Put(m, at + go * l, n, 0.5f, 1.0f, shade);
               for (unsigned int i = 0; i < 3; i++)
                  m.indices.push_back(v + i);
               continue;
            }
            const float l = size * (0.65f + 0.6f * dice.Roll()), w = l * k.slim * 0.5f;
            const V3 go = Unit(out + dir * 0.55f + dice.Ball() * 0.35f + V3{ 0, -k.hang * 1.6f, 0 });
            // The blade faces the sky as far as its stalk lets it.
            const V3 face = Unit(V3{ 0, 1, 0 } + out * 0.35f + dice.Ball() * 0.65f);
            const V3 across = Unit(Cross(go, face)), n = Unit(Cross(across, go));
            const V3 stalk = at + go * (l * 0.18f), lift = n * (w * 0.35f), curl = n * (-l * 0.12f);
            const V3 left = Unit(n - across * 0.33f), right = Unit(n + across * 0.33f);
            Put(m, stalk, n, 0.5f, 0.0f, shade);
            Put(m, stalk + go * (l * 0.34f) - across * w + lift, left, 0.0f, 0.34f, shade);
            Put(m, stalk + go * (l * 0.68f) - across * (w * 0.78f) + lift + curl * 0.4f, left, 0.11f, 0.68f, shade);
            Put(m, stalk + go * l + curl, n, 0.5f, 1.0f, shade);
            Put(m, stalk + go * (l * 0.68f) + across * (w * 0.78f) + lift + curl * 0.4f, right, 0.89f, 0.68f, shade);
            Put(m, stalk + go * (l * 0.34f) + across * w + lift, right, 1.0f, 0.34f, shade);
            for (unsigned int i : { 0u, 2u, 1u, 0u, 3u, 2u, 0u, 4u, 3u, 0u, 5u, 4u })
               m.indices.push_back(v + i);
         }
      }
      return count;
   }

   // Keeps every `keep`-th leaf, scaled to preserve the exact summed area of the
   // `keep` leaves it replaces, with their average shade and a normal blended
   // toward their mean normal so far crowns match the originals without blotches.
   void Thin(const Mesh& from, bool needles, size_t keep, Mesh& m)
   {
      const size_t per = needles ? 3 : 6, n = from.vertices.size() / per;
      const size_t outCount = (n + keep - 1) / keep;
      const size_t outVerts = outCount * (needles ? 3 : 4);
      const size_t outInds = outCount * (needles ? 3 : 6);
      m.vertices.reserve(m.vertices.size() + outVerts);
      m.vertexColor.reserve(m.vertexColor.size() + outVerts * 3);
      m.indices.reserve(m.indices.size() + outInds);
      const float sqrtKeep = std::sqrt((float)keep);
      const float maxGrow = sqrtKeep * kFoldGrow * 1.15f;
      const float fallbackGrow = sqrtKeep * (needles ? 1.0f : kFoldGrow);
      auto triArea = [](V3 a, V3 b, V3 c) {
         const V3 cr = Cross(b - a, c - a);
         return 0.5f * std::sqrt(Dot(cr, cr));
      };
      // Blend harder toward the cluster mean normal at coarser far levels.
      const float normBlend = std::clamp(0.30f + 0.15f * std::log2((float)std::max<size_t>(keep, 1)), 0.0f, 0.80f);
      for (size_t base = 0; base < n; base += keep)
      {
         const size_t end = std::min(base + keep, n);
         const size_t i = std::min(base + keep / 2, end - 1);
         float shadeSum = 0.0f, areaSum = 0.0f;
         V3 nSum = {};
         for (size_t g = base; g < end; g++)
         {
            const Vertex* gv = &from.vertices[g * per];
            auto gat = [&](size_t k) { return V3{ gv[k].px, gv[k].py, gv[k].pz }; };
            shadeSum += from.vertexColor[g * per * 3];
            nSum = nSum + Unit({ gv[0].nx, gv[0].ny, gv[0].nz });
            if (needles)
               areaSum += triArea(gat(0), gat(1), gat(2));
            else
            {
               const V3 p0 = gat(0);
               areaSum += triArea(p0, gat(2), gat(1)) + triArea(p0, gat(3), gat(2)) + triArea(p0, gat(4), gat(3)) + triArea(p0, gat(5), gat(4));
            }
         }
         const float groupCount = (float)(end - base);
         const float shade = shadeSum / groupCount;
         const Vertex* v = &from.vertices[i * per];
         auto at = [&](size_t k) { return V3{ v[k].px, v[k].py, v[k].pz }; };
         V3 c[4] = { at(0), at(1), at(2), {} };
         if (!needles)
            c[1] = (at(1) + at(2)) * 0.5f, c[2] = at(3), c[3] = (at(4) + at(5)) * 0.5f;
         const int corners = needles ? 3 : 4;
         const float keptArea = needles ? triArea(c[0], c[1], c[2]) : (triArea(c[0], c[2], c[1]) + triArea(c[0], c[3], c[2]));
         const float grow = keptArea > 1e-9f ? std::clamp(std::sqrt(areaSum / keptArea), 1.0f, maxGrow) : fallbackGrow;
         V3 mid = {};
         for (int k = 0; k < corners; k++)
            mid = mid + c[k] * (1.0f / corners);
         const V3 leafN = Unit({ v[0].nx, v[0].ny, v[0].nz });
         const V3 avgN = Unit(nSum);
         const V3 up = Unit(leafN * (1.0f - normBlend) + avgN * normBlend);
         const float us[4] = { 0.5f, 0.0f, needles ? 1.0f : 0.5f, 1.0f }, vs[4] = { 0.0f, 0.5f, 1.0f, 0.5f };
         const unsigned int first = (unsigned int)m.vertices.size();
         for (int k = 0; k < corners; k++)
            Put(m, mid + (c[k] - mid) * grow, up, us[k], vs[k], shade);
         if (needles)
            for (unsigned int k : { 0u, 1u, 2u })
               m.indices.push_back(first + k);
         else
            for (unsigned int k : { 0u, 2u, 1u, 0u, 3u, 2u })
               m.indices.push_back(first + k);
      }
   }
}

void Tree::Build(const Settings& s, Grown& out)
{
   out = Grown();
   const Kind& k = kKinds[std::clamp(s.species, 0, (int)kSpeciesCount - 1)];
   Dice dice((uint64_t)(uint32_t)s.seed * kSpeciesCount + s.species);
   if (s.species == kPine)
      Whorls(s, k, dice, out.joints);
   else
      Reach(s, k, dice, out.joints);
   Thicken(out.joints, s.height * k.trunk, s.height * 0.00045f);
   if (k.leader > 0.8f)
      Taper(out.joints, s.height, s.height * 0.00045f);
   Smooth(out.joints);
   const Dice before = dice;
   Skin(s, dice, out.joints, out.wood, s.sides);
   out.leafCount = Leaf(s, k, dice, out.joints, out.foliage);
   if (s.far)
   {
      out.farWood.resize(kFarLevels);
      out.farFoliage.resize(kFarLevels);
      static const float kThinnest[kFarLevels] = { 0.05f, 0.10f, 0.20f };   // of the trunk
      static const int kSides[kFarLevels] = { 5, 4, 3 };
      size_t keep = 1;
      for (int f = 0; f < kFarLevels; f++)
      {
         keep *= 4;
         Dice same = before;
         Skin(s, same, out.joints, out.farWood[f], kSides[f], out.joints[0].r * kThinnest[f], (size_t)f + 2);
         Thin(out.foliage, s.species == kPine, keep, out.farFoliage[f]);
      }
   }
   for (const Joint& j : out.joints)
   {
      out.tall = std::max(out.tall, j.p[1]);
      out.crown = std::max(out.crown, std::sqrt(j.p[0] * j.p[0] + j.p[2] * j.p[2]));
   }
}
