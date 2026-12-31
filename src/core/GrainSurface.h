#pragma once

// A surface that is solid in one place, rough in another and loose grains in a third: the zero set of
//     f(p) = g(p) - sigma(p) * n(p)
// where g comes from the mean distance field of a shape, n is unit variance noise at the grain size and
// sigma says how far the surface may wander. The idea is the Gaussian process implicit surface of
// ReCache-GPIS (Aguerre, arXiv 2612.25430), in its frozen form: one realization, drawn once.
//
// No GL here. The path tracer's shader (Render3DGrain.h) repeats Field() and Trace() line for line;
// tools and tests call these directly and compare against TraceBrute().

#include <cstdint>
#include <vector>

namespace Grain
{
// The noise is clamped here, so sigma * kClamp bounds how far the surface can wander and empty space
// can be skipped without missing anything.
constexpr float kClamp = 3.5f;
constexpr int kNoiseSide = 128;     // voxels per side of the periodic noise volume
constexpr float kNoiseKappa = 3.0f; // voxels per grain length
constexpr float kBeta = 0.5f;       // how fast grains thin out away from the shape
constexpr float kImpulses = 1.5f;   // impulses per grain length cubed
constexpr int kMaxSteps = 1500;

struct Vec3
{
   float x = 0.0f, y = 0.0f, z = 0.0f;
};

// Unit variance noise whose correlation is exp(-d^2 / (2 l^2)): sparse convolution of +-1 impulses with
// exp(-r^2 / l^2), cut off at 3 l / sqrt(2), on a periodic volume. `data` is the cache of it.
struct Noise
{
   struct Impulse
   {
      float x, y, z, w; // voxels, weight
   };
   std::vector<float> data; // kNoiseSide^3
   std::vector<Impulse> impulses;
   float scale = 1.0f;   // brought the cache to unit variance
   float maxGrad = 1.0f; // largest gradient of the cache, per grain length

   void Build(uint32_t seed);
   float Cached(float x, float y, float z) const; // trilinear, periodic, voxel units
   float Direct(float x, float y, float z) const; // the sum itself, same voxel units (slow)
};

// Signed distance to a triangle mesh on a grid, negative inside (non-zero winding, voted over 3 axes).
struct Distance
{
   int nx = 0, ny = 0, nz = 0;
   float lo[3] = { 0, 0, 0 };
   float h = 1.0f;           // voxel size
   std::vector<float> data;  // x fastest
   float boxLo[3] = { 0, 0, 0 }, boxHi[3] = { 0, 0, 0 }; // the mesh's own box
   float thickness = 0.0f;   // largest depth inside

   // tris: 9 floats per triangle. resolution: voxels along the longest side.
   bool Build(const std::vector<float>& tris, int resolution);
   float Sample(float x, float y, float z) const; // outside the grid: a lower bound
   float Size() const;                            // longest side of the mesh box
};

enum From { kTop = 0, kBottom, kRight, kLeft, kFront, kBack, kOutside, kCore, kFromCount };

// The knobs, as the node shows them. Lengths are fractions of the shape's longest side.
struct Knobs
{
   float grain = 0.018f;  // grain size
   float crumble = 0.5f;  // how far the front has eaten across the shape
   int from = kTop;       // where it starts
   float edge = 0.45f;    // width of the front
   float scatter = 0.05f; // how far loose grains fly
   float thin = 1.1f;     // how few grains are left
   float fall = 0.0f;     // grains sag downward
   float rough = 0.004f;  // roughness of the part still whole
   float fine = 0.0f;     // share of half size grains in the loose part
   float patchy = 0.25f;  // ragged front
   int seed = 1;
};

// The knobs in the shape's own units: exactly what the shader gets as uniforms.
struct Field
{
   float ell = 0.02f, sigRough = 0.0f, sigLoose = 0.1f, thin = 1.1f, fine = 0.0f, fall = 0.0f;
   float centre[3] = { 0, 0, 0 };
   float dir[3] = { 0, 1, 0 };
   int radial = 0;          // 0 along dir, 1 from outside in, -1 from the core out
   float start = 0.0f, width = 1.0f, patch = 0.0f;
   float off[3] = { 0, 0, 0 };  // seed's shift of the noise, voxels
   float maxGrad = 4.0f;        // from the noise
   float thickness = 0.0f;      // from the distance field
};

Field MakeField(const Knobs& k, const Distance& mean, const Noise& noise);

struct Sample
{
   float f;   // < 0 solid
   float m;   // 0 whole .. 1 loose
   float sig;
   float mu;  // mean distance after the sag
};

// direct: evaluate the noise sum instead of the cache (the slow reference).
Sample Eval(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& p, bool direct = false);

struct Hit
{
   bool hit = false;
   float t = 0.0f;
   int steps = 0;
};

// First crossing along o + t d (d unit) between tMin and tMax: empty space skipped by the mean's
// distance, steps inside the band bounded by the field's slope, the crossing refined by bisection.
Hit Trace(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& o, const Vec3& d, float tMin, float tMax);
// The slow way: fixed steps of grain / 32 across the whole interval, no skipping.
Hit TraceBrute(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& o, const Vec3& d, float tMin,
               float tMax, bool direct = false);
// The box outside which there is nothing.
void Bounds(const Field& fd, const Distance& mean, float lo[3], float hi[3]);
Vec3 Normal(const Field& fd, const Distance& mean, const Noise& noise, const Vec3& p);

// The rotation that gives the second copy of the noise (hides the volume's period).
extern const float kRot[9];
} // namespace Grain
