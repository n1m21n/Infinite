#pragma once

#include <vector>

// Constrained Delaunay triangulation of points in a plane: every segment asked for stays an edge. Own
// implementation. Orientation tests are exact (points sit on a 2^26 integer grid), so it cannot tangle.
class PlanarMesh
{
public:
   // Points may only be added inside the box given here.
   PlanarMesh(double x0, double y0, double x1, double y1);

   // Returns the point's index; a point that falls on an earlier one returns that one.
   int Add(double x, double y);
   // False when the segment would cross one asked for before (it is then left out).
   bool Constrain(int a, int b);

   struct Tri { int v[3]; int n[3]; unsigned char fixed; }; // n[i] and bit i belong to the edge opposite v[i]
   const std::vector<Tri>& Tris() const { return mTris; }
   bool IsCorner(int v) const { return v < 3; }   // one of the three helper points around everything
   double X(int v) const { return mX0 + (double)mP[v].x / mScale; }
   double Y(int v) const { return mY0 + (double)mP[v].y / mScale; }

private:
   struct Pt { long long x, y; };
   long long Side(int a, int b, int c) const;
   long long Side(int a, int b, const Pt& c) const;
   bool InCircle(int a, int b, int c, int d) const;
   void Link(int t, int from, int to);
   bool Flip(int t, int i);
   void Settle(std::vector<int>& stack, int p);
   int TriWith(int v) const;

   std::vector<Pt> mP;
   std::vector<Tri> mTris;
   std::vector<int> mAt;    // a triangle at each point
   double mX0, mY0, mScale;
   int mLast = 0;
};
