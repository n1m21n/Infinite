#include "SimulationNodes.h"

#include "gl3.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <set>
#include <thread>

#include "Transport.h"
#include "GeometryOpNodes.h"
#include "BenchReport.h"
#include "GLUtil.h"
#include "SimThreads.h"

namespace
{
   const std::vector<std::string> kEmitShapeNames = { "Point", "Sphere", "Box", "Disc" };

   // 120Hz. Fast enough that gravity and drag integrate cleanly, slow enough
   // that a heavy patch is not spending all its time here.
   const float kFixedStep = 1.0f / 120.0f;

   // A frame that stalls (window drag, file dialog, a slow first compile) would
   // otherwise hand the accumulator a huge dt and make the simulation run a
   // thousand steps at once to catch up. Time is dropped instead.
   const float kMaxCatchUp = 0.25f;

   // Most pieces a particle's step is cut into while it flies near a collider.
   constexpr int kColliderHops = 4;
}

const std::vector<std::string>& ParticleSystemNode::EmitShapeNames() { return kEmitShapeNames; }

namespace
{
   // xorshift rather than rand(): deterministic, self-contained, and it does not
   // disturb any other caller's global random sequence.
   inline float NextFloat(unsigned int& state)
   {
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return (float)(state & 0xFFFFFF) / (float)0xFFFFFF;
   }

   inline float NextSigned(unsigned int& state)
   {
      return NextFloat(state) * 2.0f - 1.0f;
   }

   // Cheap value noise, used for turbulence. Not smooth enough to look like
   // curl noise up close, but at particle scale the difference does not read.
   inline float Noise3(float x, float y, float z)
   {
      const float v = std::sin(x * 12.9898f + y * 78.233f + z * 37.719f) * 43758.5453f;
      return (v - std::floor(v)) * 2.0f - 1.0f;
   }
}

void ParticleSystemNode::Reset()
{
   mParticles.clear();
   mAliveCount = 0;
   mAccumulator = 0.0f;
   mEmitCarry = 0.0f;
   mLastBeats = -1.0;
   // Reseeded from the parameter so a rewind reproduces the same run exactly.
   // fmod keeps every non-negative seed under 4.29M on its old stream; a
   // negative or huge seed used to be an undefined float->unsigned cast.
   mRandState = (unsigned int)std::fmod(std::fabs((double)seed) * 1000.0, 4294967296.0) + 1u;
   // The GPU side restarts at the next cook (Reset may run off the GL thread).
   mBirths = 0;
   mGpuClearPending = true;
   mLiveCount = 0;
   mGpuPoints.liveCount = 0;
   mBoundsValid = false;
   mBoundsPending = false;   // a reduction still in flight is from the old run
   mSimSeconds = 0.0;
   mResets++;                // ... and so is a count in flight
   mCountStale = true;
   mRevision = NextMeshRevision();
   mCpuRevision = mRevision;
   mGpuPoints.revision = mRevision;
}

int ParticleSystemNode::Cap() const
{
   return std::max(0, std::min(maxParticles, mGpuActive ? kGpuMaxParticles : kCpuMaxParticles));
}

size_t ParticleSystemNode::AliveCount() const
{
   return mGpuActive ? (size_t)std::max(0LL, mLiveCount) : mAliveCount;
}

const GpuPoints* ParticleSystemNode::GetGpuPoints()
{
   if (bypassed)
      return emitSource ? emitSource->GetGpuPoints() : nullptr;
   return mGpuActive ? &mGpuPoints : nullptr;
}

void ParticleSystemNode::BirthShape(unsigned int& rng, float pos[3], float nrm[3]) const
{
   pos[0] = pos[1] = pos[2] = 0.0f;
   nrm[0] = nrm[1] = nrm[2] = 0.0f;
   switch (emitShape)
   {
      case kSphere:
      {
         // Rejection-free direction, then a cube-root radius so the interior
         // fills evenly instead of clumping at the centre.
         const float u = NextSigned(rng);
         const float theta = NextFloat(rng) * 6.28318530718f;
         const float r = std::cbrt(NextFloat(rng)) * emitRadius;
         const float s = std::sqrt(std::max(0.0f, 1.0f - u * u));
         pos[0] = r * s * std::cos(theta);
         pos[1] = r * u;
         pos[2] = r * s * std::sin(theta);
         nrm[0] = s * std::cos(theta); nrm[1] = u; nrm[2] = s * std::sin(theta);
         break;
      }
      case kBox:
      {
         pos[0] = NextSigned(rng) * emitRadius;
         pos[1] = NextSigned(rng) * emitRadius;
         pos[2] = NextSigned(rng) * emitRadius;
         const float len = std::sqrt(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
         if (len > 1e-6f)
            for (int k = 0; k < 3; k++)
               nrm[k] = pos[k] / len;
         break;
      }
      case kDisc:
      {
         const float theta = NextFloat(rng) * 6.28318530718f;
         const float r = std::sqrt(NextFloat(rng)) * emitRadius;
         pos[0] = r * std::cos(theta);
         pos[1] = 0.0f;
         pos[2] = r * std::sin(theta);
         nrm[1] = 1.0f;
         break;
      }
      case kPoint:
      default:
         break; // the launch direction stands in (Emit)
   }
}

void ParticleSystemNode::Emit(int count)
{
   const int cap = Cap();
   const bool fromInput = EmittingFromInput();
   // Slots below the cursor are known to be alive, so each particle takes the
   // lowest dead slot exactly as a scan from zero would, without rescanning.
   size_t freeHint = 0;
   for (int i = 0; i < count; i++)
   {
      Particle p;

      // Spawn position by emitter shape, or a birth point off the emit pin.
      // The shape path draws from the generator exactly as it always has, so
      // a patch saved before the emit pin keeps its run.
      float nrm[3];
      const EmitSample* sample = nullptr;
      if (fromInput)
      {
         const size_t n = mEmitSamples.size();
         sample = &mEmitSamples[std::min(n - 1, (size_t)(NextFloat(mRandState) * (float)n))];
         p.px = sample->p[0]; p.py = sample->p[1]; p.pz = sample->p[2];
         nrm[0] = sample->n[0]; nrm[1] = sample->n[1]; nrm[2] = sample->n[2];
      }
      else
      {
         float pos[3];
         BirthShape(mRandState, pos, nrm);
         p.px = pos[0]; p.py = pos[1]; p.pz = pos[2];
      }

      // Velocity: the emitter direction, blended toward a random direction by
      // spread, so spread 0 is a beam and 1 is omnidirectional.
      float dir[3] = { dirX, dirY, dirZ };
      const float dirLen = std::sqrt(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
      if (dirLen > 1e-5f) { dir[0] /= dirLen; dir[1] /= dirLen; dir[2] /= dirLen; }
      else { dir[0] = 0.0f; dir[1] = 1.0f; dir[2] = 0.0f; }
      if (!fromInput && emitShape == kPoint)
         for (int k = 0; k < 3; k++)
            nrm[k] = dir[k];

      float rnd[3] = { NextSigned(mRandState), NextSigned(mRandState), NextSigned(mRandState) };
      const float rndLen = std::sqrt(rnd[0]*rnd[0] + rnd[1]*rnd[1] + rnd[2]*rnd[2]);
      if (rndLen > 1e-5f) { rnd[0] /= rndLen; rnd[1] /= rndLen; rnd[2] /= rndLen; }

      const float blend = std::max(0.0f, std::min(spread, 1.0f));
      float vel[3] = {
         dir[0] * (1.0f - blend) + rnd[0] * blend,
         dir[1] * (1.0f - blend) + rnd[1] * blend,
         dir[2] * (1.0f - blend) + rnd[2] * blend
      };
      const float velLen = std::sqrt(vel[0]*vel[0] + vel[1]*vel[1] + vel[2]*vel[2]);
      if (velLen > 1e-5f) { vel[0] /= velLen; vel[1] /= velLen; vel[2] /= velLen; }

      const float speed = initialSpeed * (1.0f + NextSigned(mRandState) * speedRandom);
      p.vx = vel[0] * speed + nrm[0] * speedAlongNormal;
      p.vy = vel[1] * speed + nrm[1] * speedAlongNormal;
      p.vz = vel[2] * speed + nrm[2] * speedAlongNormal;

      p.life = std::max(0.05f, lifetime * (1.0f + NextSigned(mRandState) * lifetimeRandom));
      p.age = 0.0f;
      p.scale = startSize;
      if (sample != nullptr && copySourceColor)
      {
         p.r = sample->c[0]; p.g = sample->c[1]; p.b = sample->c[2];
      }
      else
      {
         p.r = startColor[0]; p.g = startColor[1]; p.b = startColor[2];
      }
      p.hasColor = true;
      p.alive = true;

      // Reuse a dead slot before growing: at steady state the array stops
      // reallocating entirely.
      bool placed = false;
      for (size_t s = freeHint; s < mParticles.size(); s++)
      {
         if (!mParticles[s].alive)
         {
            mParticles[s] = p;
            placed = true;
            freeHint = s + 1;
            break;
         }
      }
      if (!placed)
         freeHint = mParticles.size();
      if (!placed)
      {
         if ((int)mParticles.size() >= cap)
            return; // at capacity and nothing recyclable; drop the rest
         mParticles.push_back(p);
      }
   }
}

int ParticleSystemNode::sMaxThreads = 0;

void ParticleSystemNode::StepRange(size_t begin, size_t end, float dt)
{
   const float invMass = 1.0f / std::max(0.1f, mass);
   const float dragFactor = std::max(0.0f, 1.0f - drag * invMass * dt);
   const float turb = turbulence * invMass;
   // Emitting from geometry with its colour: the colour set at birth stays.
   const bool keepColor = copySourceColor && EmittingFromInput();
   const float sCurve = std::max(0.05f, sizeCurve);
   const float cCurve = std::max(0.05f, colorCurve);
   const bool windy = !mFields.empty();
   const bool solid = collider != nullptr && mCol.Active();
   const simshared::WindUse use = SimForces::Use(mFields, mSimSeconds);

   for (size_t i = begin; i < end; i++)
   {
      Particle& p = mParticles[i];
      if (!p.alive)
         continue;

      p.age += dt;
      if (p.life > 0.0f && p.age >= p.life)
      {
         p.alive = false;
         continue;
      }

      p.vx += gravityX * dt;
      p.vy += gravityY * dt;
      p.vz += gravityZ * dt;

      if (windy)
      {
         const simshared::float3 w = simshared::windAt(mFields.data(), use, simshared::float3(p.px, p.py, p.pz));
         p.vx += w.x * invMass * dt;
         p.vy += w.y * invMass * dt;
         p.vz += w.z * invMass * dt;
      }

      if (turb > 0.0f)
      {
         const float s = turbulenceScale;
         p.vx += Noise3(p.px * s, p.py * s, p.pz * s) * turb * dt;
         p.vy += Noise3(p.py * s + 31.4f, p.pz * s, p.px * s) * turb * dt;
         p.vz += Noise3(p.pz * s, p.px * s + 17.1f, p.py * s) * turb * dt;
      }

      p.vx *= dragFactor;
      p.vy *= dragFactor;
      p.vz *= dragFactor;

      if (solid)
      {
         // Short hops, so a fast particle meets a thin wall instead of stepping over it.
         const simshared::ColliderP& g = mCol.Params();
         const float hop = std::sqrt(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz) * dt;
         const int hops = std::max(1, std::min(kColliderHops, (int)std::ceil(hop / (g.lo.w * 0.5f))));
         const float hdt = dt / (float)hops;
         for (int h = 0; h < hops; h++)
         {
            p.px += p.vx * hdt;
            p.py += p.vy * hdt;
            p.pz += p.vz * hdt;
            const simshared::ColliderHit hit = simshared::colliderNear(mCol.Tris().As<simshared::float4>(), mCol.GridTri().As<unsigned int>(), mCol.GridDist().As<float>(),
                                                                       g, simshared::float3(p.px, p.py, p.pz), 0.0f, mColReach);
            if (hit.found == 0 || hit.side >= 0.0f || hit.dist > mColReach)
               continue;
            // How fast the surface itself moves there, so a swung bat throws what it hits.
            const Mat4& b = mColBack;
            const float sx = (p.px - (b.m[0] * p.px + b.m[4] * p.py + b.m[8] * p.pz + b.m[12])) * mColRate;
            const float sy = (p.py - (b.m[1] * p.px + b.m[5] * p.py + b.m[9] * p.pz + b.m[13])) * mColRate;
            const float sz = (p.pz - (b.m[2] * p.px + b.m[6] * p.py + b.m[10] * p.pz + b.m[14])) * mColRate;
            float rx = p.vx - sx, ry = p.vy - sy, rz = p.vz - sz;
            const float nx = hit.normal.x, ny = hit.normal.y, nz = hit.normal.z;
            const float into = rx * nx + ry * ny + rz * nz;
            if (into >= 0.0f)
               continue;   // already on its way out (born inside, or behind an open sheet)
            rx -= into * nx; ry -= into * ny; rz -= into * nz;
            const float slide = std::sqrt(rx * rx + ry * ry + rz * rz);
            const float keep = slide > 1e-6f ? std::max(0.0f, 1.0f + groundFriction * into * (1.0f + groundBounce) / slide) : 0.0f;
            const float out = -groundBounce * into;
            p.vx = sx + rx * keep + nx * out;
            p.vy = sy + ry * keep + ny * out;
            p.vz = sz + rz * keep + nz * out;
            p.px -= hit.side * nx;
            p.py -= hit.side * ny;
            p.pz -= hit.side * nz;
         }
      }
      else
      {
         p.px += p.vx * dt;
         p.py += p.vy * dt;
         p.pz += p.vz * dt;
      }

      if (groundEnabled && p.py < groundHeight)
      {
         p.py = groundHeight;
         if (p.vy < 0.0f)
         {
            // What sliding loses is a share of what the ground stopped, so a resting particle slows as on a real floor.
            const float slide = std::sqrt(p.vx * p.vx + p.vz * p.vz);
            const float keep = slide > 1e-6f ? std::max(0.0f, 1.0f + groundFriction * p.vy * (1.0f + groundBounce) / slide) : 0.0f;
            p.vx *= keep;
            p.vz *= keep;
            p.vy *= -groundBounce;
         }
      }

      const float t = (p.life > 0.0f) ? std::min(1.0f, p.age / p.life) : 0.0f;
      const float ts = sCurve == 1.0f ? t : std::pow(t, sCurve);
      p.scale = startSize + (endSize - startSize) * ts;
      if (!keepColor)
      {
         const float tc = cCurve == 1.0f ? t : std::pow(t, cCurve);
         p.r = startColor[0] + (endColor[0] - startColor[0]) * tc;
         p.g = startColor[1] + (endColor[1] - startColor[1]) * tc;
         p.b = startColor[2] + (endColor[2] - startColor[2]) * tc;
      }
   }
}

// Every particle moves on its own (the turbulence reads only that particle's
// position), so slices of the array can step on separate threads and the result
// is the same as one pass.
void ParticleSystemNode::Step(float dt)
{
   const size_t n = mParticles.size();
   constexpr size_t kMinPerThread = 16384;
   const unsigned hw = sMaxThreads > 0 ? (unsigned)sMaxThreads : std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
   const size_t threads = std::min<size_t>(hw, n / kMinPerThread);
   if (threads < 2)
   {
      StepRange(0, n, dt);
      return;
   }
   const size_t chunk = (n + threads - 1) / threads;
   std::vector<std::thread> workers;
   workers.reserve(threads - 1);
   for (size_t t = 1; t < threads; t++)
      workers.emplace_back([this, t, chunk, n, dt]() { StepRange(t * chunk, std::min(n, (t + 1) * chunk), dt); });
   StepRange(0, std::min(n, chunk), dt);
   for (std::thread& w : workers)
      w.join();
}

// Birth points from the emit pin. GPU points are sampled in the shader where
// they are; anything else becomes a table of world-space samples, rebuilt only
// when the geometry, its revision or its placement changes.
void ParticleSystemNode::PullEmitSamples()
{
   mEmitGpu = nullptr;
   mCookWarning.clear();
   if (!emitFromInput || emitSource == nullptr)
      return;

   if (mGpuActive)
   {
      // The GPU textures carry no normals, and a normal only matters for
      // "speed along normal". With that on and a CPU cloud to read, take the
      // table path so the points' own normals are used, as on the CPU run.
      // Sources with no CPU cloud (Image to Points) keep the GPU path, whose
      // normal is +Z.
      const GpuPoints* gp = emitSource->GetGpuPoints();
      if (gp != nullptr && speedAlongNormal != 0.0f)
      {
         const std::vector<Particle>* withNormals = emitSource->GetPointCloud();
         if (withNormals != nullptr && !withNormals->empty())
            gp = nullptr;
      }
      if (gp != nullptr)
      {
         if (gp->count > 0)
         {
            mEmitGpu = gp;
            mEmitGpuModel = Mat4::Multiply(emitSource->GetModelMatrix(), gp->pointMatrix);
            if (gp->hasBounds)
            {
               for (int k = 0; k < 3; k++) { mEmitLo[k] = 1e30f; mEmitHi[k] = -1e30f; }
               for (int corner = 0; corner < 8; corner++)
               {
                  const float c[3] = { (corner & 1) ? gp->hi[0] : gp->lo[0],
                                       (corner & 2) ? gp->hi[1] : gp->lo[1],
                                       (corner & 4) ? gp->hi[2] : gp->lo[2] };
                  for (int k = 0; k < 3; k++)
                  {
                     const float w = mEmitGpuModel.m[k] * c[0] + mEmitGpuModel.m[4 + k] * c[1] +
                                     mEmitGpuModel.m[8 + k] * c[2] + mEmitGpuModel.m[12 + k];
                     mEmitLo[k] = std::min(mEmitLo[k], w);
                     mEmitHi[k] = std::max(mEmitHi[k], w);
                  }
               }
               mEmitHasBounds = true;
            }
            else
            {
               mEmitHasBounds = false;
            }
            return;
         }
      }
   }

   const std::vector<Particle>* cloud = emitSource->GetPointCloud();
   const bool useCloud = cloud != nullptr && !cloud->empty();
   InstanceOnPointsNode* instancer = useCloud ? nullptr : FindInstancer(emitSource);
   const unsigned long long revision = useCloud ? emitSource->PointCloudRevision() : emitSource->MeshRevision();
   const Mat4 model = emitSource->GetModelMatrix();
   if (mEmitSamplesFrom == (const void*)emitSource && mEmitSamplesRevision == revision &&
       mEmitSamplesModel == model && mEmitSamplesCloud == useCloud &&
       (!instancer || mEmitSamplesInstances == ResolveInstanceTransforms(emitSource, instancer).size()))
   {
      if (mEmitSamples.empty())
         mCookWarning = "Nothing to emit from: the emit pin's geometry is empty";
      return;
   }
   mEmitSamplesFrom = emitSource;
   mEmitSamplesRevision = revision;
   mEmitSamplesModel = model;
   mEmitSamplesCloud = useCloud;
   mEmitSamplesInstances = instancer ? ResolveInstanceTransforms(emitSource, instancer).size() : 0;
   mEmitSamplesStamp++;
   mEmitSamples.clear();

   const Material material = emitSource->GetMaterial();
   auto toWorld = [&model](const float in[3], float out[3])
   {
      for (int k = 0; k < 3; k++)
         out[k] = model.m[k] * in[0] + model.m[4 + k] * in[1] + model.m[8 + k] * in[2] + model.m[12 + k];
   };
   auto toWorldNormal = [&model](const float in[3], float out[3])
   {
      float len = 0.0f;
      for (int k = 0; k < 3; k++)
      {
         out[k] = model.m[k] * in[0] + model.m[4 + k] * in[1] + model.m[8 + k] * in[2];
         len += out[k] * out[k];
      }
      len = std::sqrt(len);
      if (len > 1e-8f)
         for (int k = 0; k < 3; k++)
            out[k] /= len;
   };

   if (useCloud)
   {
      // Every alive point, thinned evenly past the table's size.
      constexpr size_t kMaxCloudSamples = 262144;
      size_t alive = 0;
      for (const Particle& q : *cloud)
         if (q.alive)
            alive++;
      const size_t stride = std::max<size_t>(1, (alive + kMaxCloudSamples - 1) / kMaxCloudSamples);
      mEmitSamples.reserve(std::min(alive, kMaxCloudSamples));
      size_t seen = 0;
      for (const Particle& q : *cloud)
      {
         if (!q.alive || (seen++ % stride) != 0)
            continue;
         EmitSample s;
         const float p[3] = { q.px, q.py, q.pz };
         const float n[3] = { q.nx, q.ny, q.nz };
         toWorld(p, s.p);
         toWorldNormal(n, s.n);
         s.c[0] = q.hasColor ? q.r : material.color[0];
         s.c[1] = q.hasColor ? q.g : material.color[1];
         s.c[2] = q.hasColor ? q.b : material.color[2];
         mEmitSamples.push_back(s);
      }
   }
   else
   {
      Mesh realized;
      if (instancer != nullptr)
         realized = MeshOps::RealizeInstances(emitSource->GetMesh(), ResolveInstanceTransforms(emitSource, instancer),
                                              emitSource->GetInstanceGroupMatrix(), &instancer->InstanceColors(), 256);
      const Mesh& mesh = instancer != nullptr ? realized : emitSource->GetMesh();
      if (mesh.indices.size() >= 3)
      {
         // Area-weighted points on the surface: a low-poly mesh is covered,
         // not just its corners. A fixed generator, so the same mesh always
         // gives the same table and a rewind replays.
         std::vector<double> cumulative;
         cumulative.reserve(mesh.indices.size() / 3);
         double total = 0.0;
         for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
         {
            const Vertex& a = mesh.vertices[mesh.indices[t]];
            const Vertex& b = mesh.vertices[mesh.indices[t + 1]];
            const Vertex& c = mesh.vertices[mesh.indices[t + 2]];
            const float e1[3] = { b.px - a.px, b.py - a.py, b.pz - a.pz };
            const float e2[3] = { c.px - a.px, c.py - a.py, c.pz - a.pz };
            const float cx = e1[1] * e2[2] - e1[2] * e2[1];
            const float cy = e1[2] * e2[0] - e1[0] * e2[2];
            const float cz = e1[0] * e2[1] - e1[1] * e2[0];
            total += 0.5 * std::sqrt((double)cx * cx + (double)cy * cy + (double)cz * cz);
            cumulative.push_back(total);
         }
         if (total > 0.0)
         {
            constexpr int kMeshSamples = 65536;
            unsigned int rng = 0x9E3779B9u;
            mEmitSamples.reserve(kMeshSamples);
            for (int i = 0; i < kMeshSamples; i++)
            {
               const double pick = (double)NextFloat(rng) * total;
               const size_t tri = std::min(cumulative.size() - 1,
                                           (size_t)(std::lower_bound(cumulative.begin(), cumulative.end(), pick) - cumulative.begin()));
               float u = NextFloat(rng), v = NextFloat(rng);
               if (u + v > 1.0f) { u = 1.0f - u; v = 1.0f - v; }
               const float w0 = 1.0f - u - v;
               const Vertex& a = mesh.vertices[mesh.indices[tri * 3]];
               const Vertex& b = mesh.vertices[mesh.indices[tri * 3 + 1]];
               const Vertex& c = mesh.vertices[mesh.indices[tri * 3 + 2]];
               const float p[3] = { w0 * a.px + u * b.px + v * c.px, w0 * a.py + u * b.py + v * c.py,
                                    w0 * a.pz + u * b.pz + v * c.pz };
               const float n[3] = { w0 * a.nx + u * b.nx + v * c.nx, w0 * a.ny + u * b.ny + v * c.ny,
                                    w0 * a.nz + u * b.nz + v * c.nz };
               EmitSample s;
               toWorld(p, s.p);
               toWorldNormal(n, s.n);
               s.c[0] = material.color[0]; s.c[1] = material.color[1]; s.c[2] = material.color[2];
               mEmitSamples.push_back(s);
            }
         }
      }
      else
      {
         for (const Vertex& vtx : mesh.vertices)
         {
            EmitSample s;
            const float p[3] = { vtx.px, vtx.py, vtx.pz };
            const float n[3] = { vtx.nx, vtx.ny, vtx.nz };
            toWorld(p, s.p);
            toWorldNormal(n, s.n);
            s.c[0] = material.color[0]; s.c[1] = material.color[1]; s.c[2] = material.color[2];
            mEmitSamples.push_back(s);
         }
      }
   }

   mEmitHasBounds = !mEmitSamples.empty();
   for (int k = 0; k < 3; k++) { mEmitLo[k] = 1e30f; mEmitHi[k] = -1e30f; }
   for (const EmitSample& s : mEmitSamples)
      for (int k = 0; k < 3; k++)
      {
         mEmitLo[k] = std::min(mEmitLo[k], s.p[k]);
         mEmitHi[k] = std::max(mEmitHi[k], s.p[k]);
      }
   if (mEmitSamples.empty())
      mCookWarning = "Nothing to emit from: the emit pin's geometry is empty";
}

// ------------------------------------------------------------ GPU path
//
// Particle i lives in texel (i % texW, i / texW) of three state textures, a
// ping-pong pair each: A = position + age, B = velocity + life (0 = dead or
// never born), C = birth colour. One fullscreen pass per fixed step births the
// step's particles into a ring of slots (cursor = births so far mod the cap)
// and integrates the rest; a present pass writes the GpuPoints textures every
// consumer reads, with an occlusion query for the alive count. Births draw
// their random numbers from a hash of their birth number rather than a running
// generator, so the GPU run is reproducible after a rewind; it matches the CPU
// run statistically, not number for number. At the cap the ring replaces the
// oldest particles where the CPU path drops new births.

namespace
{
   const char* const kParticleCommonGlsl =
      "uint pcg(uint v) {\n"
      "   uint state = v * 747796405u + 2891336453u;\n"
      "   uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;\n"
      "   return (word >> 22u) ^ word;\n"
      "}\n"
      "float rnd(uint id, uint k) { return float(pcg(pcg(id + uSeed) + k) >> 8) / 16777215.0; }\n"
      "float rnds(uint id, uint k) { return rnd(id, k) * 2.0 - 1.0; }\n"
      // The CPU path's value noise (Noise3), term for term.
      "float noise3(float x, float y, float z) {\n"
      "   float v = sin(x * 12.9898 + y * 78.233 + z * 37.719) * 43758.5453;\n"
      "   return fract(v) * 2.0 - 1.0;\n"
      "}\n";

   // The Wind Field maths of nodes/SimWind.h, word for word in GLSL, plus the ground.
   const char* const kParticleExtrasGlsl =
      "uniform vec4 uWind[40];\n"   // 8 fields, 5 texels each: push, centre, axis, noise, more
      "uniform int uWindCount;\n"
      "uniform float uWindTime;\n"
      "uniform float uInvMass;\n"
      "uniform int uGround;\n"
      "uniform vec3 uGroundSet;\n"  // height, bounce, friction
      "uint windHash(int x, int y, int z, uint seed) {\n"
      "   uint h = uint(x) * 0x8da6b343u ^ uint(y) * 0xd8163841u ^ uint(z) * 0xcb1ab31fu ^ seed * 0x9e3779b9u;\n"
      "   h ^= h >> 15; h *= 0x2c1b3c6du;\n"
      "   h ^= h >> 12; h *= 0x297a2d39u;\n"
      "   h ^= h >> 15;\n"
      "   return h;\n"
      "}\n"
      "vec3 windCurl(vec3 p, uint seed) {\n"
      "   vec3 f = floor(p);\n"
      "   ivec3 c = ivec3(f);\n"
      "   vec3 u = p - f;\n"
      "   vec3 s = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);\n"
      "   vec3 d = 30.0 * u * u * (u * (u - 2.0) + 1.0);\n"
      "   vec3 gx = vec3(0.0), gy = vec3(0.0), gz = vec3(0.0);\n"
      "   for (int i = 0; i < 8; i++) {\n"
      "      int ox = i & 1, oy = (i >> 1) & 1, oz = i >> 2;\n"
      "      uint h = windHash(c.x + ox, c.y + oy, c.z + oz, seed);\n"
      "      vec3 v = vec3(float(h & 1023u), float((h >> 10) & 1023u), float((h >> 20) & 1023u)) / 511.5 - 1.0;\n"
      "      float wx = ox == 1 ? s.x : 1.0 - s.x;\n"
      "      float wy = oy == 1 ? s.y : 1.0 - s.y;\n"
      "      float wz = oz == 1 ? s.z : 1.0 - s.z;\n"
      "      gx += v * ((ox == 1 ? d.x : -d.x) * wy * wz);\n"
      "      gy += v * (wx * (oy == 1 ? d.y : -d.y) * wz);\n"
      "      gz += v * (wx * wy * (oz == 1 ? d.z : -d.z));\n"
      "   }\n"
      "   return vec3(gy.z - gz.y, gz.x - gx.z, gx.y - gy.x);\n"
      "}\n"
      "float windGust(float t, uint seed) {\n"
      "   float f = floor(t);\n"
      "   float u = t - f;\n"
      "   float a = float(windHash(int(f), 0, 0, seed) & 65535u) / 32767.5 - 1.0;\n"
      "   float b = float(windHash(int(f) + 1, 0, 0, seed) & 65535u) / 32767.5 - 1.0;\n"
      "   return a + (b - a) * u * u * (3.0 - 2.0 * u);\n"
      "}\n"
      "vec3 windOne(int k, vec3 p, float t) {\n"
      "   vec4 wPush = uWind[k * 5], wCentre = uWind[k * 5 + 1], wAxis = uWind[k * 5 + 2];\n"
      "   vec4 wNoise = uWind[k * 5 + 3], wMore = uWind[k * 5 + 4];\n"
      "   vec3 r = p - wCentre.xyz;\n"
      "   float dist = length(r);\n"
      "   float fall = 1.0;\n"
      "   if (wCentre.w > 0.0) {\n"
      "      float q = dist / wCentre.w;\n"
      "      if (q >= 1.0) return vec3(0.0);\n"
      "      fall = (1.0 - q * q) * (1.0 - q * q);\n"
      "   }\n"
      "   uint seed = uint(wMore.y);\n"
      "   vec3 push = wPush.xyz;\n"
      "   float speed = length(push);\n"
      "   vec3 a = push;\n"
      "   if (wPush.w > 0.0 && speed > 0.0) {\n"
      "      float along = dot(p, push) / speed;\n"
      "      a = push * max(0.0, 1.0 + wPush.w * windGust(t * wNoise.w - along * 0.35, seed + 7u));\n"
      "   }\n"
      "   if (wNoise.x > 0.0) {\n"
      "      vec3 way = speed > 0.0 ? push / speed : vec3(0.37, 0.74, 0.56);\n"
      "      vec3 q = (p - way * (wNoise.z * t)) * wNoise.y;\n"
      "      a += (windCurl(q, seed) + windCurl(q * 2.03 + 17.1, seed + 1u) * 0.4) * (wNoise.x * 0.7);\n"
      "   }\n"
      "   if (dist > 1e-5) {\n"
      "      vec3 side = cross(wAxis.xyz, r);\n"
      "      float sl = length(side);\n"
      "      if (wAxis.w != 0.0 && sl > 1e-5) a += side * (wAxis.w * min(1.0, sl * 4.0) / sl);\n"
      "      a -= r * (wMore.x * min(1.0, dist * 4.0) / dist);\n"
      "   }\n"
      "   return a * fall;\n"
      "}\n";

   // nodes/SimCollide.h's nearest-triangle query, reading its grid and triangles from textures.
   const char* const kParticleColliderGlsl =
      "uniform sampler2D uColGrid;\n"
      "uniform sampler2D uColTris;\n"
      "uniform vec4 uColLo;\n"       // corner, cell size
      "uniform ivec3 uColSize;\n"
      "uniform float uColReach;\n"
      "uniform mat4 uColBack;\n"
      "uniform float uColRate;\n"
      "vec2 colGrid(ivec3 g) {\n"
      "   int j = g.x + uColSize.x * (g.y + uColSize.y * g.z);\n"
      "   return texelFetch(uColGrid, ivec2(j & 2047, j >> 11), 0).xy;\n"
      "}\n"
      "vec3 colTri(int j) { return texelFetch(uColTris, ivec2(j & 2047, j >> 11), 0).xyz; }\n"
      "vec3 colClosest(vec3 p, vec3 a, vec3 b, vec3 c) {\n"
      "   vec3 ab = b - a, ac = c - a, ap = p - a;\n"
      "   float d1 = dot(ab, ap), d2 = dot(ac, ap);\n"
      "   if (d1 <= 0.0 && d2 <= 0.0) return a;\n"
      "   vec3 bp = p - b;\n"
      "   float d3 = dot(ab, bp), d4 = dot(ac, bp);\n"
      "   if (d3 >= 0.0 && d4 <= d3) return b;\n"
      "   float vc = d1 * d4 - d3 * d2;\n"
      "   if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) return a + ab * (d1 / (d1 - d3));\n"
      "   vec3 cp = p - c;\n"
      "   float d5 = dot(ab, cp), d6 = dot(ac, cp);\n"
      "   if (d6 >= 0.0 && d5 <= d6) return c;\n"
      "   float vb = d5 * d2 - d1 * d6;\n"
      "   if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) return a + ac * (d2 / (d2 - d6));\n"
      "   float va = d3 * d6 - d5 * d4;\n"
      "   if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));\n"
      "   float denom = 1.0 / (va + vb + vc);\n"
      "   return a + ab * (vb * denom) + ac * (vc * denom);\n"
      "}\n"
      "void collide(inout vec3 p, inout vec3 vel) {\n"
      "   vec3 f = (p - uColLo.xyz) / uColLo.w;\n"
      "   if (!all(greaterThanEqual(f, vec3(0.0)))) return;\n"
      "   if (any(greaterThanEqual(f, vec3(uColSize - 1)))) return;\n"
      "   ivec3 c = ivec3(f);\n"
      "   float d = colGrid(ivec3(f + 0.5)).y;\n"
      "   if (d > uColLo.w * 0.9 || d < -(uColReach + uColLo.w * 0.9)) return;\n"
      "   float bestD = 1e30, bestSide = 0.0;\n"
      "   vec3 n = vec3(0.0);\n"
      "   int last = -1, best = -1;\n"
      "   for (int k = 0; k < 8; k++) {\n"
      "      int t = int(colGrid(c + ivec3(k & 1, (k >> 1) & 1, k >> 2)).x);\n"
      "      if (t < 0 || t == last || t == best) continue;\n"
      "      last = t;\n"
      "      vec3 off = p - colClosest(p, colTri(t * 4), colTri(t * 4 + 1), colTri(t * 4 + 2));\n"
      "      float dist = length(off);\n"
      "      vec3 tn = colTri(t * 4 + 3);\n"
      "      float side = dot(off, tn);\n"
      "      bool tie = abs(dist - bestD) <= 1e-4 * uColLo.w;\n"
      "      if (tie ? abs(side) > abs(bestSide) : dist < bestD) { bestD = dist; bestSide = side; n = tn; best = t; }\n"
      "   }\n"
      "   if (best < 0 || bestSide >= 0.0 || bestD > uColReach) return;\n"
      "   vec3 surface = (p - (uColBack * vec4(p, 1.0)).xyz) * uColRate;\n"
      "   vec3 rel = vel - surface;\n"
      "   float into = dot(rel, n);\n"
      "   if (into >= 0.0) return;\n"
      "   rel -= into * n;\n"
      "   float slide = length(rel);\n"
      "   rel *= slide > 1e-6 ? max(0.0, 1.0 + uGroundSet.z * into * (1.0 + uGroundSet.y) / slide) : 0.0;\n"
      "   vel = surface + rel - n * (uGroundSet.y * into);\n"
      "   p -= n * bestSide;\n"
      "}\n";

   // Without extras the text is the one every older patch has always run.
   std::string ParticleSimSource(bool extras, bool solid)
   {
      return std::string(
         "#version 150\n"
         "uniform sampler2D uStateA;\n"
         "uniform sampler2D uStateB;\n"
         "uniform sampler2D uStateC;\n"
         "uniform sampler2D uEmitTable;\n"   // CPU birth points, 3 texels each (pos, normal, colour)
         "uniform sampler2D uEmitPos;\n"     // or the emit pin's GPU points
         "uniform sampler2D uEmitColor;\n"
         "uniform int uEmitMode;\n"          // 0 shape, 1 table, 2 GPU points
         "uniform int uEmitCount;\n"
         "uniform int uEmitTexW;\n"
         "uniform mat4 uEmitModel;\n"
         "uniform int uTexW;\n"
         "uniform int uCap;\n"
         "uniform int uCursor;\n"
         "uniform int uBirths;\n"
         "uniform uint uBirthStart;\n"
         "uniform uint uSeed;\n"
         "uniform int uShape;\n"
         "uniform float uRadius;\n"
         "uniform vec3 uDir;\n"
         "uniform float uSpread;\n"
         "uniform float uSpeed;\n"
         "uniform float uSpeedRandom;\n"
         "uniform float uSpeedAlongNormal;\n"
         "uniform float uLifetime;\n"
         "uniform float uLifetimeRandom;\n"
         "uniform vec3 uStartColor;\n"
         "uniform int uCopyColor;\n"
         "uniform vec3 uGravity;\n"
         "uniform float uDragFactor;\n"
         "uniform float uTurb;\n"
         "uniform float uTurbScale;\n"
         "uniform float uDt;\n"
         "out vec4 outA;\n"
         "out vec4 outB;\n"
         "out vec4 outC;\n") +
         kParticleCommonGlsl + (extras ? kParticleExtrasGlsl : "") + (solid ? kParticleColliderGlsl : "") +
         "vec4 tableTexel(int j) { return texelFetch(uEmitTable, ivec2(j % uEmitTexW, j / uEmitTexW), 0); }\n"
         "void main() {\n"
         "   ivec2 cell = ivec2(gl_FragCoord.xy);\n"
         "   int i = cell.y * uTexW + cell.x;\n"
         "   if (i >= uCap) { outA = vec4(0.0); outB = vec4(0.0); outC = vec4(0.0); return; }\n"
         "   vec4 a = texelFetch(uStateA, cell, 0);\n"
         "   vec4 b = texelFetch(uStateB, cell, 0);\n"
         "   vec4 c = texelFetch(uStateC, cell, 0);\n"
         "   int d = i - uCursor;\n"
         "   if (d < 0) d += uCap;\n"
         "   if (d < uBirths) {\n"
         "      uint id = uBirthStart + uint(d);\n"
         "      vec3 pos = vec3(0.0), nrm = vec3(0.0), col = uStartColor;\n"
         "      bool born = true;\n"
         "      if (uEmitMode == 1) {\n"
         "         int s = int(pcg(id ^ 0x68E31DA4u) % uint(uEmitCount));\n"
         "         pos = tableTexel(s * 3).xyz; nrm = tableTexel(s * 3 + 1).xyz;\n"
         "         if (uCopyColor == 1) col = tableTexel(s * 3 + 2).rgb;\n"
         "      } else if (uEmitMode == 2) {\n"
         // A hidden source point (w == 0) is no birth place: try a few others.
         "         born = false;\n"
         "         for (uint t = 0u; t < 8u && !born; t++) {\n"
         "            int s = int(pcg(id ^ (0x68E31DA4u + t * 0x1B56C4E9u)) % uint(uEmitCount));\n"
         "            ivec2 sc = ivec2(s % uEmitTexW, s / uEmitTexW);\n"
         "            vec4 sp = texelFetch(uEmitPos, sc, 0);\n"
         "            if (sp.w > 0.0) {\n"
         "               born = true;\n"
         "               pos = (uEmitModel * vec4(sp.xyz, 1.0)).xyz;\n"
         "               nrm = normalize(mat3(uEmitModel) * vec3(0.0, 0.0, 1.0));\n"
         "               if (uCopyColor == 1) col = texelFetch(uEmitColor, sc, 0).rgb;\n"
         "            }\n"
         "         }\n"
         "      } else if (uShape == 1) {\n"
         "         float u = rnds(id, 0u);\n"
         "         float theta = rnd(id, 1u) * 6.28318530718;\n"
         "         float r = pow(rnd(id, 2u), 1.0 / 3.0) * uRadius;\n"
         "         float s = sqrt(max(0.0, 1.0 - u * u));\n"
         "         nrm = vec3(s * cos(theta), u, s * sin(theta));\n"
         "         pos = r * nrm;\n"
         "      } else if (uShape == 2) {\n"
         "         pos = vec3(rnds(id, 0u), rnds(id, 1u), rnds(id, 2u)) * uRadius;\n"
         "         if (length(pos) > 1e-6) nrm = normalize(pos);\n"
         "      } else if (uShape == 3) {\n"
         "         float theta = rnd(id, 0u) * 6.28318530718;\n"
         "         float r = sqrt(rnd(id, 1u)) * uRadius;\n"
         "         pos = vec3(r * cos(theta), 0.0, r * sin(theta));\n"
         "         nrm = vec3(0.0, 1.0, 0.0);\n"
         "      } else {\n"
         "         nrm = uDir;\n"
         "      }\n"
         "      vec3 rv = vec3(rnds(id, 3u), rnds(id, 4u), rnds(id, 5u));\n"
         "      if (length(rv) > 1e-5) rv = normalize(rv);\n"
         "      float blend = clamp(uSpread, 0.0, 1.0);\n"
         "      vec3 v = uDir * (1.0 - blend) + rv * blend;\n"
         "      if (length(v) > 1e-5) v = normalize(v);\n"
         "      float speed = uSpeed * (1.0 + rnds(id, 6u) * uSpeedRandom);\n"
         "      float life = max(0.05, uLifetime * (1.0 + rnds(id, 7u) * uLifetimeRandom));\n"
         "      a = vec4(pos, 0.0);\n"
         "      b = vec4(v * speed + nrm * uSpeedAlongNormal, born ? life : 0.0);\n"
         "      c = vec4(col, 1.0);\n"
         "   }\n"
         "   if (b.w > 0.0) {\n"
         "      a.w += uDt;\n"
         "      if (a.w >= b.w) {\n"
         "         b.w = 0.0;\n"
         "      } else {\n"
         "         vec3 vel = b.xyz + uGravity * uDt;\n" +
         (extras ? "         for (int w = 0; w < uWindCount; w++) vel += windOne(w, a.xyz, uWindTime) * (uInvMass * uDt);\n" : "") +
         "         if (uTurb > 0.0) {\n"
         "            float s = uTurbScale;\n"
         "            vec3 p = a.xyz;\n"
         "            vel.x += noise3(p.x * s, p.y * s, p.z * s) * uTurb * uDt;\n"
         "            vel.y += noise3(p.y * s + 31.4, p.z * s, p.x * s) * uTurb * uDt;\n"
         "            vel.z += noise3(p.z * s, p.x * s + 17.1, p.y * s) * uTurb * uDt;\n"
         "         }\n"
         "         vel *= uDragFactor;\n" +
         (solid ? "         int hops = clamp(int(ceil(length(vel) * uDt / (uColLo.w * 0.5))), 1, " + std::to_string(kColliderHops) + ");\n"
                  "         float hdt = uDt / float(hops);\n"
                  "         for (int h = 0; h < hops; h++) { a.xyz += vel * hdt; collide(a.xyz, vel); }\n"
                : std::string("         a.xyz += vel * uDt;\n")) +
         (extras ? "         if (uGround == 1 && a.y < uGroundSet.x) {\n"
                   "            a.y = uGroundSet.x;\n"
                   "            if (vel.y < 0.0) {\n"
                   "               float slide = length(vel.xz);\n"
                   "               vel.xz *= slide > 1e-6 ? max(0.0, 1.0 + uGroundSet.z * vel.y * (1.0 + uGroundSet.y) / slide) : 0.0;\n"
                   "               vel.y *= -uGroundSet.y;\n"
                   "            }\n"
                   "         }\n" : "") +
         "         b.xyz = vel;\n"
         "      }\n"
         "   }\n"
         "   outA = a;\n"
         "   outB = b;\n"
         "   outC = c;\n"
         "}\n";
   }

   const char* const kParticlePresentSource =
      "#version 150\n"
      "uniform sampler2D uStateA;\n"
      "uniform sampler2D uStateB;\n"
      "uniform sampler2D uStateC;\n"
      "uniform int uCopyColor;\n"
      "uniform vec3 uStartColor;\n"
      "uniform vec3 uEndColor;\n"
      "uniform float uStartSize;\n"
      "uniform float uEndSize;\n"
      "uniform float uSizeCurve;\n"
      "uniform float uColorCurve;\n"
      "uniform float uBaseSize;\n"
      "out vec4 outPos;\n"
      "out vec4 outColor;\n"
      "void main() {\n"
      "   ivec2 cell = ivec2(gl_FragCoord.xy);\n"
      "   vec4 a = texelFetch(uStateA, cell, 0);\n"
      "   vec4 b = texelFetch(uStateB, cell, 0);\n"
      // Dead and unborn slots keep the clear (w = 0 hides a point) and pass no
      // sample, so the occlusion query counts the living.
      "   if (b.w <= 0.0) discard;\n"
      "   float t = clamp(a.w / b.w, 0.0, 1.0);\n"
      "   float size = mix(uStartSize, uEndSize, pow(t, uSizeCurve));\n"
      "   outPos = vec4(a.xyz, size * uBaseSize);\n"
      "   outColor = vec4(uCopyColor == 1 ? texelFetch(uStateC, cell, 0).rgb\n"
      "                                   : mix(uStartColor, uEndColor, pow(t, uColorCurve)), t);\n"
      "}\n";

   // Min/max of the living particles' positions (and their top speed), 16 x 16
   // texels per output: three levels take 1024 x 1024 down to one texel.
   const char* const kParticleBoundsSource =
      "#version 150\n"
      "uniform sampler2D uSrcA;\n"
      "uniform sampler2D uSrcB;\n"
      "uniform ivec2 uSrcSize;\n"
      "uniform int uFirst;\n"
      "out vec4 outMin;\n"
      "out vec4 outMax;\n"
      "void main() {\n"
      "   ivec2 base = ivec2(gl_FragCoord.xy) * 16;\n"
      "   vec4 mn = vec4(1e30);\n"
      "   vec4 mx = vec4(-1e30);\n"
      "   for (int y = 0; y < 16; y++) {\n"
      "      for (int x = 0; x < 16; x++) {\n"
      "         ivec2 c = base + ivec2(x, y);\n"
      "         if (c.x >= uSrcSize.x || c.y >= uSrcSize.y) continue;\n"
      "         vec4 a = texelFetch(uSrcA, c, 0);\n"
      "         vec4 b = texelFetch(uSrcB, c, 0);\n"
      "         if (uFirst == 1) {\n"
      "            if (b.w <= 0.0) continue;\n"
      "            mn.xyz = min(mn.xyz, a.xyz);\n"
      "            mx.xyz = max(mx.xyz, a.xyz);\n"
      "            mx.w = max(mx.w, length(b.xyz));\n"
      "         } else {\n"
      "            mn = min(mn, a);\n"
      "            mx = max(mx, b);\n"
      "         }\n"
      "      }\n"
      "   }\n"
      "   outMin = mn;\n"
      "   outMax = mx;\n"
      "}\n";

   unsigned int MakeStateTexture(int w, int h, GLenum internalFormat, const char* label)
   {
      unsigned int tex = 0;
      glGenTextures(1, &tex);
      glBindTexture(GL_TEXTURE_2D, tex);
      glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, w, h, 0, GL_RGBA, GL_FLOAT, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      Bench::GpuMem::RecordTexture(tex, Bench::GpuMemCategory::RenderTargets, w, h, internalFormat, false, label);
      return tex;
   }

   void DeleteStateTexture(unsigned int& tex)
   {
      if (tex == 0)
         return;
      Bench::GpuMem::ReleaseTexture(tex);
      glDeleteTextures(1, &tex);
      tex = 0;
   }

   // An FBO over `count` textures, each output of `program` routed to its
   // attachment by name (GLSL 150 has no layout qualifiers to fix them).
   unsigned int MakeMrtFbo(const unsigned int* tex, int count, unsigned int program, const char* const* outputs)
   {
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      unsigned int fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      GLenum bufs[4] = { GL_NONE, GL_NONE, GL_NONE, GL_NONE };
      bool ok = count <= 4;
      for (int k = 0; k < count && ok; k++)
      {
         glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + k, GL_TEXTURE_2D, tex[k], 0);
         const GLint loc = glGetFragDataLocation(program, outputs[k]);
         if (loc < 0 || loc >= count || bufs[loc] != GL_NONE)
            ok = false;
         else
            bufs[loc] = GL_COLOR_ATTACHMENT0 + k;
      }
      if (ok)
      {
         glDrawBuffers(count, bufs);
         ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
      }
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      if (!ok)
      {
         glDeleteFramebuffers(1, &fbo);
         return 0;
      }
      return fbo;
   }

   void BindSampler(unsigned int program, const char* name, int unit, unsigned int tex)
   {
      glActiveTexture(GL_TEXTURE0 + unit);
      glBindTexture(GL_TEXTURE_2D, tex);
      glUniform1i(GLUtil::UniformLoc(program, name), unit);
   }
}

ParticleSystemNode::~ParticleSystemNode()
{
   ReleaseGpu();
   if (mSimProgram != 0)
      glDeleteProgram(mSimProgram);
   if (mSimExtrasProgram != 0)
      glDeleteProgram(mSimExtrasProgram);
   if (mSimCollideProgram != 0)
      glDeleteProgram(mSimCollideProgram);
   if (mPresentProgram != 0)
      glDeleteProgram(mPresentProgram);
   if (mBoundsProgram != 0)
      glDeleteProgram(mBoundsProgram);
}

void ParticleSystemNode::ReleaseGpu()
{
   for (int s = 0; s < 2; s++)
   {
      if (mSimFbo[s] != 0)
         glDeleteFramebuffers(1, &mSimFbo[s]);
      mSimFbo[s] = 0;
      for (int k = 0; k < 3; k++)
         DeleteStateTexture(mSimTex[s][k]);
   }
   for (int l = 0; l < 3; l++)
   {
      if (mBoundsFbo[l] != 0)
         glDeleteFramebuffers(1, &mBoundsFbo[l]);
      mBoundsFbo[l] = 0;
      DeleteStateTexture(mBoundsTex[l][0]);
      DeleteStateTexture(mBoundsTex[l][1]);
   }
   if (mBoundsPbo != 0)
      glDeleteBuffers(1, &mBoundsPbo);
   mBoundsPbo = 0;
   if (mBoundsSync != nullptr)
      glDeleteSync((GLsync)mBoundsSync);
   mBoundsSync = nullptr;
   mBoundsPending = false;
   DeleteStateTexture(mColGridTex);
   DeleteStateTexture(mColTriTex);
   mColTexStamp = 0;
   DeleteStateTexture(mEmitTex);
   mEmitTexCount = 0;
   mEmitTexStamp = 0;
   GpuPointsGL::DestroyTarget(mOut);
   if (mCountQuery != 0)
      glDeleteQueries(1, &mCountQuery);
   mCountQuery = 0;
   mCountPending = false;
   mGpuCap = 0;
   mGpuAlloc = 0;
   mGpuPoints = GpuPoints();
}

bool ParticleSystemNode::EnsureGpu(int alloc, int cap)
{
   if (mSimProgram == 0 || mPresentProgram == 0 || mBoundsProgram == 0)
   {
      if (mSimProgram == 0)
         mSimProgram = GLUtil::CompileProgram(ParticleSimSource(false, false).c_str());
      if (mPresentProgram == 0)
         mPresentProgram = GLUtil::CompileProgram(kParticlePresentSource);
      if (mBoundsProgram == 0)
         mBoundsProgram = GLUtil::CompileProgram(kParticleBoundsSource);
      if (mSimProgram == 0 || mPresentProgram == 0 || mBoundsProgram == 0)
         return false;
   }
   if (mGpuAlloc == alloc && mSimFbo[0] != 0)
   {
      mGpuCap = cap;
      mGpuPoints.count = cap;
      return true;
   }
   ReleaseGpu();

   const int slots = std::max(1, alloc);
   const int texW = std::min(1024, slots);
   const int texH = (slots + texW - 1) / texW;
   static const char* const kSimOutputs[3] = { "outA", "outB", "outC" };
   for (int s = 0; s < 2; s++)
   {
      mSimTex[s][0] = MakeStateTexture(texW, texH, GL_RGBA32F, "ParticleSystem_State");
      // Velocity and life: full floats, or half with halfVelocity (D3.2).
      mSimTex[s][1] = MakeStateTexture(texW, texH, halfVelocity ? GL_RGBA16F : GL_RGBA32F, "ParticleSystem_State");
      // Birth colour: half floats are plenty for a colour.
      mSimTex[s][2] = MakeStateTexture(texW, texH, GL_RGBA16F, "ParticleSystem_State");
      mSimFbo[s] = MakeMrtFbo(mSimTex[s], 3, mSimProgram, kSimOutputs);
      if (mSimFbo[s] == 0)
      {
         ReleaseGpu();
         return false;
      }
   }
   if (!GpuPointsGL::EnsureTarget(mOut, texW, texH, "ParticleSystem_GpuPoints"))
   {
      ReleaseGpu();
      return false;
   }
   GpuPointsGL::BindOutputs(mOut, mPresentProgram, "outPos", "outColor");

   static const char* const kBoundsOutputs[2] = { "outMin", "outMax" };
   int w = texW, h = texH;
   for (int l = 0; l < 3; l++)
   {
      w = (w + 15) / 16;
      h = (h + 15) / 16;
      mBoundsW[l] = w;
      mBoundsH[l] = h;
      mBoundsTex[l][0] = MakeStateTexture(w, h, GL_RGBA32F, "ParticleSystem_Bounds");
      mBoundsTex[l][1] = MakeStateTexture(w, h, GL_RGBA32F, "ParticleSystem_Bounds");
      mBoundsFbo[l] = MakeMrtFbo(mBoundsTex[l], 2, mBoundsProgram, kBoundsOutputs);
      if (mBoundsFbo[l] == 0)
      {
         ReleaseGpu();
         return false;
      }
   }
   glGenBuffers(1, &mBoundsPbo);
   glBindBuffer(GL_PIXEL_PACK_BUFFER, mBoundsPbo);
   glBufferData(GL_PIXEL_PACK_BUFFER, 8 * sizeof(float), nullptr, GL_STREAM_READ);
   glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
   glGenQueries(1, &mCountQuery);

   mGpuAlloc = alloc;
   mGpuCap = cap;
   mGpuTexH = texH;
   mGpuHalfVelocity = halfVelocity;
   mGpuPoints = GpuPoints();
   mGpuPoints.posTex = mOut.posTex;
   mGpuPoints.colorTex = mOut.colorTex;
   mGpuPoints.texW = texW;
   mGpuPoints.texH = texH;
   mGpuPoints.count = cap;
   mGpuPoints.pointMatrix = Mat4::Identity();
   mGpuPoints.liveCount = 0;
   return true;
}

void ParticleSystemNode::ClearGpuState()
{
   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glClearColor(0, 0, 0, 0);
   for (int s = 0; s < 2; s++)
   {
      glBindFramebuffer(GL_FRAMEBUFFER, mSimFbo[s]);
      glClear(GL_COLOR_BUFFER_BIT);
   }
   glBindFramebuffer(GL_FRAMEBUFFER, mOut.fbo);
   glClear(GL_COLOR_BUFFER_BIT);
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
   mSimRead = 0;
   mGpuPoints.hasBounds = false;
   mGpuPoints.liveCount = 0;
}

// The collider as triangles and a nearest-triangle grid, made again only when the mesh or its place changes.
// Bench::GpuMem tracks both textures through the state-texture helpers.
void ParticleSystemNode::RefreshCollider(float frameSeconds)
{
   const Mat4 model = collider != nullptr ? collider->GetModelMatrix() : Mat4::Identity();
   const bool had = mCol.Active();
   const bool moved = had && collider != nullptr && !(model == mColModel);
   mColRate = 0.0f;
   if (moved && frameSeconds > 0.0f)
   {
      mColBack = Mat4::Multiply(mColModel, Mat4::Inverse(model));
      mColRate = 1.0f / frameSeconds;
   }
   mColModel = model;
   if (!mColMesh.Refresh(collider))
      return;
   mColStamp++;
   const std::vector<float>& tris = mColMesh.Tris();
   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   for (size_t i = 0; i < tris.size(); i++)
   {
      lo[i % 3] = std::min(lo[i % 3], tris[i]);
      hi[i % 3] = std::max(hi[i % 3], tris[i]);
   }
   const float longest = tris.empty() ? 0.0f : std::max(hi[0] - lo[0], std::max(hi[1] - lo[1], hi[2] - lo[2]));
   mColReach = longest * 0.1f;   // deeper than this it is more likely across a thin wall than through it
   mCol.Build(tris, mColMesh.Normals(), 0.0f, mColReach);
}

void ParticleSystemNode::UploadCollider()
{
   if (mColTexStamp == mColStamp && mColGridTex != 0)
      return;
   mColTexStamp = mColStamp;
   constexpr int kTexW = 2048;
   const simshared::ColliderP& g = mCol.Params();
   const size_t nodes = (size_t)g.size.x * (size_t)g.size.y * (size_t)g.size.z;
   const int gridRows = (int)((nodes + kTexW - 1) / kTexW);
   std::vector<float> data((size_t)gridRows * kTexW * 2, -1.0f);
   const unsigned int* tri = mCol.GridTri().As<unsigned int>();
   const float* dist = mCol.GridDist().As<float>();
   for (size_t i = 0; i < nodes; i++)
   {
      data[i * 2] = tri[i] == 0xffffffffu ? -1.0f : (float)tri[i];
      data[i * 2 + 1] = dist[i];
   }
   DeleteStateTexture(mColGridTex);
   mColGridTex = MakeStateTexture(kTexW, gridRows, GL_RG32F, "ParticleSystem_ColliderGrid");
   glBindTexture(GL_TEXTURE_2D, mColGridTex);
   glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, gridRows, GL_RG, GL_FLOAT, data.data());

   const size_t texels = (size_t)g.size.w * 4;
   const int triRows = (int)((texels + kTexW - 1) / kTexW);
   data.assign((size_t)triRows * kTexW * 4, 0.0f);
   std::copy(mCol.Tris().As<float>(), mCol.Tris().As<float>() + texels * 4, data.begin());
   DeleteStateTexture(mColTriTex);
   mColTriTex = MakeStateTexture(kTexW, triRows, GL_RGBA32F, "ParticleSystem_ColliderTris");
   glBindTexture(GL_TEXTURE_2D, mColTriTex);
   glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, triRows, GL_RGBA, GL_FLOAT, data.data());
   glBindTexture(GL_TEXTURE_2D, 0);
}

void ParticleSystemNode::GpuStep(float dt, int births)
{
   const int cap = mGpuCap;
   births = std::max(0, std::min(births, cap));

   // The emit pin's birth points, uploaded when they change.
   int emitMode = 0;
   if (EmittingFromInput())
   {
      if (mEmitGpu != nullptr)
      {
         emitMode = 2;
      }
      else
      {
         emitMode = 1;
         if (mEmitTexStamp != mEmitSamplesStamp || mEmitTex == 0)
         {
            const int texels = (int)mEmitSamples.size() * 3;
            const int rows = (texels + 1023) / 1024;
            std::vector<float> data((size_t)rows * 1024 * 4, 0.0f);
            for (size_t s = 0; s < mEmitSamples.size(); s++)
            {
               const EmitSample& e = mEmitSamples[s];
               float* t = &data[s * 12];
               t[0] = e.p[0]; t[1] = e.p[1]; t[2] = e.p[2];
               t[4] = e.n[0]; t[5] = e.n[1]; t[6] = e.n[2];
               t[8] = e.c[0]; t[9] = e.c[1]; t[10] = e.c[2];
            }
            DeleteStateTexture(mEmitTex);
            mEmitTex = MakeStateTexture(1024, rows, GL_RGBA32F, "ParticleSystem_Emit");
            glBindTexture(GL_TEXTURE_2D, mEmitTex);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, rows, GL_RGBA, GL_FLOAT, data.data());
            glBindTexture(GL_TEXTURE_2D, 0);
            mEmitTexCount = (int)mEmitSamples.size();
            mEmitTexStamp = mEmitSamplesStamp;
         }
      }
   }

   float dir[3] = { dirX, dirY, dirZ };
   const float dirLen = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
   if (dirLen > 1e-5f) { dir[0] /= dirLen; dir[1] /= dirLen; dir[2] /= dirLen; }
   else { dir[0] = 0.0f; dir[1] = 1.0f; dir[2] = 0.0f; }
   const float invMass = 1.0f / std::max(0.1f, mass);
   const unsigned int seedHash = (unsigned int)std::fmod(std::fabs((double)seed) * 1000.0, 4294967296.0);

   const int write = 1 - mSimRead;
   GLUtil::Fbo target;
   target.fbo = mSimFbo[write];
   target.tex = mSimTex[write][0];
   target.w = mGpuPoints.texW;
   target.h = mGpuTexH;
   target.internalFormat = GL_RGBA32F;
   // Wind and the ground live in a second program, a mesh collider in a third, each built the first time it is used.
   const bool wantSolid = collider != nullptr && mCol.Active();
   if (wantSolid && mSimCollideProgram == 0)
      mSimCollideProgram = GLUtil::CompileProgram(ParticleSimSource(true, true).c_str());
   const bool solid = wantSolid && mSimCollideProgram != 0;
   if (solid)
      UploadCollider();
   const bool extras = !solid && (groundEnabled || !mFields.empty());
   if (extras && mSimExtrasProgram == 0)
      mSimExtrasProgram = GLUtil::CompileProgram(ParticleSimSource(true, false).c_str());
   const bool useExtras = solid || (extras && mSimExtrasProgram != 0);
   const unsigned int prog = solid ? mSimCollideProgram : useExtras ? mSimExtrasProgram : mSimProgram;
   GLUtil::RunShaderPass(target, prog, [&]()
   {
      // The linker numbers each program's outputs, so two programs sharing a target route them again.
      if (mSimExtrasProgram != 0 || mSimCollideProgram != 0)
      {
         static const char* const kOutputs[3] = { "outA", "outB", "outC" };
         GLenum bufs[3] = { GL_NONE, GL_NONE, GL_NONE };
         for (int k = 0; k < 3; k++)
         {
            const GLint loc = glGetFragDataLocation(prog, kOutputs[k]);
            if (loc >= 0 && loc < 3)
               bufs[loc] = GL_COLOR_ATTACHMENT0 + k;
         }
         glDrawBuffers(3, bufs);
      }
      BindSampler(prog, "uStateA", 0, mSimTex[mSimRead][0]);
      BindSampler(prog, "uStateB", 1, mSimTex[mSimRead][1]);
      BindSampler(prog, "uStateC", 2, mSimTex[mSimRead][2]);
      BindSampler(prog, "uEmitTable", 3, emitMode == 1 ? mEmitTex : 0);
      BindSampler(prog, "uEmitPos", 4, emitMode == 2 ? mEmitGpu->posTex : 0);
      BindSampler(prog, "uEmitColor", 5, emitMode == 2 ? mEmitGpu->colorTex : 0);
      glUniform1i(GLUtil::UniformLoc(prog, "uEmitMode"), emitMode);
      glUniform1i(GLUtil::UniformLoc(prog, "uEmitCount"),
                  emitMode == 1 ? std::max(1, mEmitTexCount) : emitMode == 2 ? std::max(1, mEmitGpu->count) : 1);
      glUniform1i(GLUtil::UniformLoc(prog, "uEmitTexW"), emitMode == 2 ? std::max(1, mEmitGpu->texW) : 1024);
      glUniformMatrix4fv(GLUtil::UniformLoc(prog, "uEmitModel"), 1, GL_FALSE, mEmitGpuModel.m);
      glUniform1i(GLUtil::UniformLoc(prog, "uTexW"), mGpuPoints.texW);
      glUniform1i(GLUtil::UniformLoc(prog, "uCap"), cap);
      glUniform1i(GLUtil::UniformLoc(prog, "uCursor"), cap > 0 ? (int)(mBirths % (unsigned long long)cap) : 0);
      glUniform1i(GLUtil::UniformLoc(prog, "uBirths"), births);
      glUniform1ui(GLUtil::UniformLoc(prog, "uBirthStart"), (unsigned int)mBirths);
      glUniform1ui(GLUtil::UniformLoc(prog, "uSeed"), seedHash);
      glUniform1i(GLUtil::UniformLoc(prog, "uShape"), emitShape);
      glUniform1f(GLUtil::UniformLoc(prog, "uRadius"), emitRadius);
      glUniform3f(GLUtil::UniformLoc(prog, "uDir"), dir[0], dir[1], dir[2]);
      glUniform1f(GLUtil::UniformLoc(prog, "uSpread"), spread);
      glUniform1f(GLUtil::UniformLoc(prog, "uSpeed"), initialSpeed);
      glUniform1f(GLUtil::UniformLoc(prog, "uSpeedRandom"), speedRandom);
      glUniform1f(GLUtil::UniformLoc(prog, "uSpeedAlongNormal"), speedAlongNormal);
      glUniform1f(GLUtil::UniformLoc(prog, "uLifetime"), lifetime);
      glUniform1f(GLUtil::UniformLoc(prog, "uLifetimeRandom"), lifetimeRandom);
      glUniform3f(GLUtil::UniformLoc(prog, "uStartColor"), startColor[0], startColor[1], startColor[2]);
      glUniform1i(GLUtil::UniformLoc(prog, "uCopyColor"), (emitMode != 0 && copySourceColor) ? 1 : 0);
      glUniform3f(GLUtil::UniformLoc(prog, "uGravity"), gravityX, gravityY, gravityZ);
      glUniform1f(GLUtil::UniformLoc(prog, "uDragFactor"), std::max(0.0f, 1.0f - drag * invMass * dt));
      glUniform1f(GLUtil::UniformLoc(prog, "uTurb"), turbulence * invMass);
      glUniform1f(GLUtil::UniformLoc(prog, "uTurbScale"), turbulenceScale);
      glUniform1f(GLUtil::UniformLoc(prog, "uDt"), dt);
      if (useExtras)
      {
         glUniform1i(GLUtil::UniformLoc(prog, "uWindCount"), (int)mFields.size());
         if (!mFields.empty())
            glUniform4fv(GLUtil::UniformLoc(prog, "uWind"), (GLsizei)(mFields.size() * 5), &mFields[0].push.x);
         glUniform1f(GLUtil::UniformLoc(prog, "uWindTime"), (float)mSimSeconds);
         glUniform1f(GLUtil::UniformLoc(prog, "uInvMass"), invMass);
         glUniform1i(GLUtil::UniformLoc(prog, "uGround"), groundEnabled ? 1 : 0);
         glUniform3f(GLUtil::UniformLoc(prog, "uGroundSet"), groundHeight, groundBounce, groundFriction);
      }
      if (solid)
      {
         const simshared::ColliderP& g = mCol.Params();
         BindSampler(prog, "uColGrid", 6, mColGridTex);
         BindSampler(prog, "uColTris", 7, mColTriTex);
         glUniform4f(GLUtil::UniformLoc(prog, "uColLo"), g.lo.x, g.lo.y, g.lo.z, g.lo.w);
         glUniform3i(GLUtil::UniformLoc(prog, "uColSize"), g.size.x, g.size.y, g.size.z);
         glUniform1f(GLUtil::UniformLoc(prog, "uColReach"), mColReach);
         glUniformMatrix4fv(GLUtil::UniformLoc(prog, "uColBack"), 1, GL_FALSE, mColBack.m);
         glUniform1f(GLUtil::UniformLoc(prog, "uColRate"), mColRate);
      }
   });
   for (int unit = solid ? 7 : 5; unit >= 0; unit--)
   {
      glActiveTexture(GL_TEXTURE0 + unit);
      glBindTexture(GL_TEXTURE_2D, 0);
   }
   mSimRead = write;
   mBirths += (unsigned long long)births;
   mSimSeconds += dt;
}

void ParticleSystemNode::GpuPresent()
{
   GLUtil::Fbo target;
   target.fbo = mOut.fbo;
   target.tex = mOut.posTex;
   target.w = mOut.w;
   target.h = mOut.h;
   target.internalFormat = GL_RGBA32F;

   // One count in flight at a time; a present that cannot start one leaves
   // the count stale, and a later cook with no step recounts.
   const bool query = !mCountPending;
   mCountStale = !query;
   if (query)
      glBeginQuery(GL_SAMPLES_PASSED, mCountQuery);
   const unsigned int prog = mPresentProgram;
   const bool keepColor = copySourceColor && EmittingFromInput();
   GLUtil::RunShaderPass(target, prog, [&]()
   {
      BindSampler(prog, "uStateA", 0, mSimTex[mSimRead][0]);
      BindSampler(prog, "uStateB", 1, mSimTex[mSimRead][1]);
      BindSampler(prog, "uStateC", 2, mSimTex[mSimRead][2]);
      glUniform1i(GLUtil::UniformLoc(prog, "uCopyColor"), keepColor ? 1 : 0);
      glUniform3f(GLUtil::UniformLoc(prog, "uStartColor"), startColor[0], startColor[1], startColor[2]);
      glUniform3f(GLUtil::UniformLoc(prog, "uEndColor"), endColor[0], endColor[1], endColor[2]);
      glUniform1f(GLUtil::UniformLoc(prog, "uStartSize"), startSize);
      glUniform1f(GLUtil::UniformLoc(prog, "uEndSize"), endSize);
      glUniform1f(GLUtil::UniformLoc(prog, "uSizeCurve"), std::max(0.05f, sizeCurve));
      glUniform1f(GLUtil::UniformLoc(prog, "uColorCurve"), std::max(0.05f, colorCurve));
      glUniform1f(GLUtil::UniformLoc(prog, "uBaseSize"), PointBaseSize());
   });
   if (query)
   {
      glEndQuery(GL_SAMPLES_PASSED);
      mCountPending = true;
      mCountResets = mResets;
   }

   // Bounds: reduce now, read the one texel back next cook or later.
   if (!mBoundsPending)
   {
      for (int l = 0; l < 3; l++)
      {
         GLUtil::Fbo level;
         level.fbo = mBoundsFbo[l];
         level.tex = mBoundsTex[l][0];
         level.w = mBoundsW[l];
         level.h = mBoundsH[l];
         level.internalFormat = GL_RGBA32F;
         const unsigned int bp = mBoundsProgram;
         const unsigned int srcA = l == 0 ? mSimTex[mSimRead][0] : mBoundsTex[l - 1][0];
         const unsigned int srcB = l == 0 ? mSimTex[mSimRead][1] : mBoundsTex[l - 1][1];
         const int srcW = l == 0 ? mOut.w : mBoundsW[l - 1];
         const int srcH = l == 0 ? mOut.h : mBoundsH[l - 1];
         GLUtil::RunShaderPass(level, bp, [&]()
         {
            BindSampler(bp, "uSrcA", 0, srcA);
            BindSampler(bp, "uSrcB", 1, srcB);
            glUniform2i(GLUtil::UniformLoc(bp, "uSrcSize"), srcW, srcH);
            glUniform1i(GLUtil::UniformLoc(bp, "uFirst"), l == 0 ? 1 : 0);
         });
      }
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      glBindFramebuffer(GL_FRAMEBUFFER, mBoundsFbo[2]);
      glBindBuffer(GL_PIXEL_PACK_BUFFER, mBoundsPbo);
      glReadBuffer(GL_COLOR_ATTACHMENT0);
      glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, (void*)0);
      glReadBuffer(GL_COLOR_ATTACHMENT1);
      glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, (void*)(4 * sizeof(float)));
      glReadBuffer(GL_COLOR_ATTACHMENT0);
      glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      if (mBoundsSync != nullptr) // one dropped by a reset
         glDeleteSync((GLsync)mBoundsSync);
      mBoundsSync = (void*)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
      mBoundsPending = true;
      mBoundsIssuedAt = mSimSeconds;
   }
   for (int unit = 2; unit >= 0; unit--)
   {
      glActiveTexture(GL_TEXTURE0 + unit);
      glBindTexture(GL_TEXTURE_2D, 0);
   }
   UpdateGpuBounds();
}

void ParticleSystemNode::ReadCountQuery()
{
   if (!mCountPending)
      return;
   GLuint available = 0;
   glGetQueryObjectuiv(mCountQuery, GL_QUERY_RESULT_AVAILABLE, &available);
   if (!available)
      return;
   GLuint samples = 0;
   glGetQueryObjectuiv(mCountQuery, GL_QUERY_RESULT, &samples);
   mCountPending = false;
   if (mCountResets != mResets)
      return; // counted before a reset: mCountStale recounts
   mLiveCount = (long long)samples;
   mGpuPoints.liveCount = (int)samples;
}

void ParticleSystemNode::ReadBoundsIfReady()
{
   if (!mBoundsPending || mBoundsSync == nullptr)
      return;
   const GLenum state = glClientWaitSync((GLsync)mBoundsSync, 0, 0);
   if (state != GL_ALREADY_SIGNALED && state != GL_CONDITION_SATISFIED)
      return;
   glDeleteSync((GLsync)mBoundsSync);
   mBoundsSync = nullptr;
   mBoundsPending = false;
   float v[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
   glBindBuffer(GL_PIXEL_PACK_BUFFER, mBoundsPbo);
   glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, sizeof(v), v);
   glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
   mBoundsValid = v[0] <= v[4] && std::isfinite(v[0]) && std::isfinite(v[4]);
   for (int k = 0; k < 3; k++)
   {
      mBoundsLo[k] = v[k];
      mBoundsHi[k] = v[4 + k];
   }
   mBoundsMaxSpeed = std::isfinite(v[7]) ? std::max(0.0f, v[7]) : 0.0f;
   mBoundsAt = mBoundsIssuedAt;
}

// GpuPoints bounds: the last read-back box, grown by how far the fastest
// particle could have gone since (plus gravity and turbulence), joined with where new ones
// are born.
void ParticleSystemNode::UpdateGpuBounds()
{
   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   bool any = false;
   if (mBoundsValid)
   {
      const float lag = (float)std::max(0.0, mSimSeconds - mBoundsAt);
      const float g[3] = { gravityX, gravityY, gravityZ };
      for (int k = 0; k < 3; k++)
      {
         // Turbulence pushes up to turbulence / mass on each axis.
         const float accel = std::fabs(g[k]) + (std::fabs(turbulence) + SimForces::Strongest(mFields)) / std::max(0.1f, mass);
         const float pad = mBoundsMaxSpeed * lag + 0.5f * accel * lag * lag;
         lo[k] = mBoundsLo[k] - pad;
         hi[k] = mBoundsHi[k] + pad;
      }
      any = true;
   }
   if (mLiveCount > 0 || mBirths > 0)
   {
      float elo[3], ehi[3];
      bool have = false;
      if (EmittingFromInput())
      {
         if (mEmitHasBounds)
         {
            for (int k = 0; k < 3; k++) { elo[k] = mEmitLo[k]; ehi[k] = mEmitHi[k]; }
            have = true;
         }
      }
      else
      {
         const float r = std::fabs(emitRadius);
         for (int k = 0; k < 3; k++) { elo[k] = -r; ehi[k] = r; }
         if (emitShape == kDisc) { elo[1] = 0.0f; ehi[1] = 0.0f; }
         have = true;
      }
      if (have)
      {
         for (int k = 0; k < 3; k++)
         {
            lo[k] = std::min(lo[k], elo[k]);
            hi[k] = std::max(hi[k], ehi[k]);
         }
         any = true;
      }
   }
   mGpuPoints.hasBounds = any && lo[0] <= hi[0];
   for (int k = 0; k < 3; k++)
   {
      mGpuPoints.lo[k] = lo[k];
      mGpuPoints.hi[k] = hi[k];
   }
   mGpuPoints.maxHalfSize = std::max(std::fabs(startSize), std::fabs(endSize)) * PointBaseSize();
}

// A CPU consumer (MetaBall, Proximity Lines, a test) asked: read the GPU state
// back once per revision, slot for slot, dead slots kept as dead particles the
// way the CPU path keeps them.
void ParticleSystemNode::EnsureCpuParticles()
{
   if (!mGpuActive || mCpuRevision == mRevision || mGpuCap <= 0)
      return;
   mCpuRevision = mRevision;
   const int texW = mGpuPoints.texW;
   const size_t used = (size_t)std::min<unsigned long long>(mBirths, (unsigned long long)mGpuCap);
   mParticles.clear();
   if (used == 0)
      return;
   const int rows = (int)((used + (size_t)texW - 1) / (size_t)texW);
   const size_t texels = (size_t)rows * (size_t)texW;
   std::vector<float> a(texels * 4), b(texels * 4), pos(texels * 4), col(texels * 4);

   GLint prevFbo = 0;
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glPixelStorei(GL_PACK_ALIGNMENT, 4);
   glBindFramebuffer(GL_FRAMEBUFFER, mSimFbo[mSimRead]);
   glReadBuffer(GL_COLOR_ATTACHMENT0);
   glReadPixels(0, 0, texW, rows, GL_RGBA, GL_FLOAT, a.data());
   glReadBuffer(GL_COLOR_ATTACHMENT1);
   glReadPixels(0, 0, texW, rows, GL_RGBA, GL_FLOAT, b.data());
   glBindFramebuffer(GL_FRAMEBUFFER, mOut.fbo);
   glReadBuffer(GL_COLOR_ATTACHMENT0);
   glReadPixels(0, 0, texW, rows, GL_RGBA, GL_FLOAT, pos.data());
   glReadBuffer(GL_COLOR_ATTACHMENT1);
   glReadPixels(0, 0, texW, rows, GL_RGBA, GL_FLOAT, col.data());
   glReadBuffer(GL_COLOR_ATTACHMENT0);
   Bench::GpuMem::NoteReadback((a.size() + b.size() + pos.size() + col.size()) * sizeof(float));
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);

   const float base = std::max(1e-8f, PointBaseSize());
   mParticles.resize(used);
   for (size_t i = 0; i < used; i++)
   {
      Particle& p = mParticles[i];
      const float* sa = &a[i * 4];
      const float* sb = &b[i * 4];
      const float* sp = &pos[i * 4];
      const float* sc = &col[i * 4];
      p.px = sa[0]; p.py = sa[1]; p.pz = sa[2];
      p.age = sa[3];
      p.vx = sb[0]; p.vy = sb[1]; p.vz = sb[2];
      p.life = sb[3];
      p.alive = sb[3] > 0.0f;
      p.scale = p.alive ? sp[3] / base : 0.0f;
      p.r = sc[0]; p.g = sc[1]; p.b = sc[2];
      p.hasColor = true;
   }
}

void ParticleSystemNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (auto* upstream = dynamic_cast<INode*>(emitSource))
      upstream->CookIfNeeded(frameId);
   SimForces::Collect(windSource, frameId, mFields);
   if (auto* solid = dynamic_cast<INode*>(collider))
      solid->CookIfNeeded(frameId);

   // Bypassed: GetPointCloud() reports nothing, so stepping the emitter would
   // just burn CPU on particles nobody reads. mLastBeats is left frozen; the
   // dt clamp below already bounds the catch-up jump on resume.
   if (bypassed)
      return;

   // GPU or CPU for this run. Switching (the kill switch, a failed shader, a
   // new cap the textures do not hold) starts the run over.
   const bool wantGpu = GpuPointsGL::Enabled() && !mGpuFailed;
   const int wantCap = std::max(0, std::min(maxParticles, wantGpu ? kGpuMaxParticles : kCpuMaxParticles));
   // The textures are sized to a tier (next power of two, at least 1024), so
   // dragging or modulating max particles only changes the active count; the
   // run restarts only when the cap outgrows the textures or falls under a
   // quarter of them. The smallest tier always fits: a cap under 256 used to
   // fail the quarter test against 1024 and restart the run every cook, so
   // no particle ever lived.
   int wantAlloc = 1024;
   while (wantAlloc < wantCap && wantAlloc < kGpuMaxParticles)
      wantAlloc *= 2;
   const bool capFits = mGpuActive && mGpuAlloc > 0 && wantCap <= mGpuAlloc &&
                        (mGpuAlloc == wantAlloc || wantCap * 4 >= mGpuAlloc) &&
                        mGpuHalfVelocity == halfVelocity;   // a new state format starts the run over
   if (wantGpu && capFits && wantCap != mGpuCap)
   {
      const bool shrank = wantCap < mGpuCap;
      mGpuCap = wantCap;
      mGpuPoints.count = wantCap;
      mCountStale = true;
      mRevision = NextMeshRevision();
      mCpuRevision = 0;        // the CPU copy (if any) covered the old count
      mGpuPoints.revision = mRevision;
      if (shrank)
         mCapShrunk = true;
   }
   else if (wantGpu != mGpuActive || (wantGpu && !capFits))
   {
      if (mGpuActive && mGpuHalfVelocity != halfVelocity)
         mGpuAlloc = 0;   // EnsureGpu remakes the textures
      mGpuActive = wantGpu && EnsureGpu(wantAlloc, wantCap);
      if (wantGpu && !mGpuActive)
      {
         mGpuFailed = true;
         ReleaseGpu();
      }
      else if (!wantGpu)
      {
         ReleaseGpu();
      }
      Reset();
   }
   if (mGpuActive)
   {
      if (mGpuClearPending)
         ClearGpuState();
      mGpuClearPending = false;
      ReadCountQuery();
      ReadBoundsIfReady();
   }

   PullEmitSamples();

   // The cap fell: slots past it die at the next sim pass. A zero-length pass
   // clears them now, so a paused patch does not keep showing them.
   if (mCapShrunk && mGpuActive)
   {
      const GLboolean blend = glIsEnabled(GL_BLEND);
      glDisable(GL_BLEND);
      GpuStep(0.0f, 0);
      GpuPresent();
      if (blend)
         glEnable(GL_BLEND);
   }
   mCapShrunk = false;

   const double beats = Transport::Instance().Beats();
   const float bpm = std::max(1.0f, Transport::Instance().Tempo());
   const double now = beats * 60.0 / (double)bpm;
   RefreshCollider(mLastBeats >= 0.0 && beats > mLastBeats ? (float)((beats - mLastBeats) * 60.0 / (double)bpm) * std::max(0.0f, timeScale) : 0.0f);

   // Keys stay good while nothing that shapes the run moves.
   if (useCache)
   {
      const unsigned long long params = SimParamHash::Of(*this) ^ (mEmitSamplesStamp * 0x9E3779B97F4A7C15ULL) ^ SimForces::Hash(mFields) ^ (mColStamp * 0xC2B2AE3D27D4EB4FULL) ^
                                        (mGpuActive ? 0x5bd1e995ULL : 0ULL);
      if (params != mCacheParams)
      {
         mCache.Clear();
         mCacheParams = params;
      }
   }
   else if (!mCache.Empty())
      mCache.Clear();

   // Rewinding must put the simulation back to nothing, or a patch's look
   // depends on how long it was left running before the rewind. With the
   // cache on, it goes back to the key at or before the playhead instead.
   if (mLastBeats < 0.0 || beats < mLastBeats)
   {
      if (useCache && mLastBeats >= 0.0 && RestoreKey(now))
      {
         mLastBeats = beats;
         return;
      }
      Reset();
      if (mGpuActive)
      {
         ClearGpuState();
         mGpuClearPending = false;
      }
      mLastBeats = beats;
      return;
   }

   // Beats to seconds, so tempo changes retime the simulation the same way they
   // retime every other time-based node.
   const double deltaBeats = beats - mLastBeats;
   const double prevSeconds = mLastBeats * 60.0 / (double)bpm;
   mLastBeats = beats;
   float dt = (float)(deltaBeats * 60.0 / (double)bpm) * std::max(0.0f, timeScale);
   if (dt <= 0.0f && !(mGpuActive && mCountStale && !mCountPending))
      return; // paused (or time scale 0): the clock did not move, so neither does the simulation
   if (useCache && dt > kMaxCatchUp)
   {
      const auto* key = mCache.AtOrBefore(now);
      if (key != nullptr && key->seconds > prevSeconds && RestoreKey(now))
         return;
   }
   dt = std::max(0.0f, std::min(dt, kMaxCatchUp));

   const int steps = StepFor(dt);
   if (useCache && steps > 0)
      TakeKey(now);
}

// Fixed steps for dt seconds of simulation time, then the GPU present and the
// alive count. A plain frame is capped at kMaxCatchUp before it gets here; a
// catch-up from a cache key covers up to the key spacing.
int ParticleSystemNode::StepFor(float dt)
{
   mAccumulator += dt;
   int steps = 0;
   const int maxSteps = (int)(std::max(dt, kMaxCatchUp) / kFixedStep) + 1;
   GLboolean prevBlend = GL_FALSE;
   if (mGpuActive)
   {
      prevBlend = glIsEnabled(GL_BLEND);
      glDisable(GL_BLEND); // state is data: no blending into the clear
   }
   while (mAccumulator >= kFixedStep && steps < maxSteps)
   {
      mEmitCarry += emitRate * kFixedStep;
      const int toEmit = (int)mEmitCarry;
      if (toEmit > 0)
         mEmitCarry -= (float)toEmit;
      if (mGpuActive)
      {
         GpuStep(kFixedStep, toEmit);
      }
      else
      {
         if (toEmit > 0)
            Emit(toEmit);
         Step(kFixedStep);
         mSimSeconds += kFixedStep;
      }
      mAccumulator -= kFixedStep;
      steps++;
   }

   if (mGpuActive)
   {
      if (steps > 0 || (mCountStale && !mCountPending))
         GpuPresent();
      if (prevBlend)
         glEnable(GL_BLEND);
      mAliveCount = (size_t)std::max(0LL, mLiveCount);
   }
   else
   {
      mAliveCount = 0;
      for (const Particle& p : mParticles)
         if (p.alive)
            mAliveCount++;
   }

   if (steps > 0)
   {
      mRevision = NextMeshRevision();
      if (mGpuActive)
         mGpuPoints.revision = mRevision;
      else
         mCpuRevision = mRevision;
   }
   return steps;
}

// A key: the run's clocks and counters, and its particles at full precision
// (the GPU state textures read back as they are).
void ParticleSystemNode::TakeKey(double seconds)
{
   if (!mCache.Wants(seconds))
      return;
   ParticleState st;
   st.accumulator = mAccumulator;
   st.emitCarry = mEmitCarry;
   st.randState = mRandState;
   st.births = mBirths;
   st.simSeconds = mSimSeconds;
   st.liveCount = mLiveCount;
   st.onGpu = mGpuActive;
   size_t bytes = sizeof(ParticleState);
   if (mGpuActive)
   {
      st.gpuAlloc = mGpuAlloc;
      st.gpuCap = mGpuCap;
      const int texW = mGpuPoints.texW, texH = mGpuTexH;
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      glPixelStorei(GL_PACK_ALIGNMENT, 4);
      glBindFramebuffer(GL_FRAMEBUFFER, mSimFbo[mSimRead]);
      for (int k = 0; k < 3; k++)
      {
         st.gpu[k].resize((size_t)texW * texH * 4);
         glReadBuffer(GL_COLOR_ATTACHMENT0 + k);
         glReadPixels(0, 0, texW, texH, GL_RGBA, GL_FLOAT, st.gpu[k].data());
         bytes += st.gpu[k].size() * sizeof(float);
      }
      glReadBuffer(GL_COLOR_ATTACHMENT0);
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      Bench::GpuMem::NoteReadback(bytes);
   }
   else
   {
      st.particles = mParticles;
      bytes += st.particles.size() * sizeof(Particle);
   }
   mCache.Add(seconds, std::move(st), bytes);
}

bool ParticleSystemNode::RestoreKey(double seconds)
{
   const auto* key = mCache.AtOrBefore(seconds);
   if (key == nullptr)
      return false;
   const ParticleState& st = key->state;
   if (st.onGpu != mGpuActive || (st.onGpu && (st.gpuAlloc != mGpuAlloc || st.gpuCap != mGpuCap)))
      return false;
   if (mGpuActive)
   {
      const int texW = mGpuPoints.texW, texH = mGpuTexH;
      for (int k = 0; k < 3; k++)
      {
         if (st.gpu[k].size() != (size_t)texW * texH * 4)
            return false;
         glBindTexture(GL_TEXTURE_2D, mSimTex[mSimRead][k]);
         glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
         glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texW, texH, GL_RGBA, GL_FLOAT, st.gpu[k].data());
      }
      glBindTexture(GL_TEXTURE_2D, 0);
      // Counts and bounds in flight are from the other timeline.
      mResets++;
      mBoundsValid = false;
      mCountStale = true;
      mLiveCount = st.liveCount;
      mGpuPoints.liveCount = (int)std::max(0LL, st.liveCount);
   }
   else
      mParticles = st.particles;
   mAccumulator = st.accumulator;
   mEmitCarry = st.emitCarry;
   mRandState = st.randState;
   mBirths = st.births;
   mSimSeconds = st.simSeconds;
   const float remain = (float)std::max(0.0, seconds - key->seconds) * std::max(0.0f, timeScale);
   const int steps = StepFor(remain);
   if (mGpuActive && steps == 0)
   {
      // Nothing stepped, but the drawn points must show the restored state.
      const GLboolean blend = glIsEnabled(GL_BLEND);
      glDisable(GL_BLEND);
      GpuPresent();
      if (blend)
         glEnable(GL_BLEND);
   }
   if (steps == 0)
   {
      mRevision = NextMeshRevision();
      if (mGpuActive)
         mGpuPoints.revision = mRevision;
      else
         mCpuRevision = mRevision;
   }
   return true;
}

// ================================================================== Cloth

namespace
{
   const std::vector<std::string> kPinModeNames = { "None", "Top edge", "Corners", "Border" };
}

const std::vector<std::string>& ClothNode::PinModeNames() { return kPinModeNames; }

void ClothNode::RebuildFromInput()
{
   mFastSheet = false;
   mMesh = Mesh();
   mRest = Mesh();
   mConstraints.clear();
   mBends.clear();
   mWeld.clear();
   mPos.clear();
   mPrev.clear();
   mRestPos.clear();
   mPinned.clear();
   mPointTriStart.clear();
   mPointTris.clear();
   mFaceNormals.clear();
   mColoursBuilt = false;
   mPipeBuilt = false;
   mCache.Clear();

   if (input == nullptr)
      return;
   Mesh srcLocal;
   if (InstanceOnPointsNode* instancer = FindInstancer(input))
   {
      srcLocal = MeshOps::RealizeInstances(input->GetMesh(), ResolveInstanceTransforms(input, instancer), input->GetInstanceGroupMatrix(), &instancer->InstanceColors(), 256);
   }
   else
   {
      srcLocal = input->GetMesh();
   }
   if (srcLocal.Empty())
      return;

   // The input's own transform sets the rest pose the cloth drapes from - a
   // draped cube that gets rotated upstream should re-drape rotated, not
   // stay pinned to its old, now-stale, world-space shape.
   const Mesh src = MeshOps::Transform(srcLocal, input->GetModelMatrix());

   mRest = src;
   mMesh = src;
   mWeld = MeshOps::BuildWeldMap(src);

   // Simulated points are the welded representatives. The map is compacted to a
   // dense range so the solver walks contiguous arrays rather than a sparse set.
   std::map<unsigned int, unsigned int> compact;
   for (size_t i = 0; i < mWeld.size(); i++)
   {
      const unsigned int rep = mWeld[i];
      if (compact.find(rep) == compact.end())
      {
         const unsigned int slot = (unsigned int)compact.size();
         compact[rep] = slot;
      }
   }
   for (size_t i = 0; i < mWeld.size(); i++)
      mWeld[i] = compact[mWeld[i]];

   const size_t pointCount = compact.size();
   mPos.resize(pointCount * 3);
   mPrev.resize(pointCount * 3);
   mRestPos.resize(pointCount * 3);
   mPinned.assign(pointCount, 0);

   for (size_t i = 0; i < src.vertices.size(); i++)
   {
      const unsigned int p = mWeld[i];
      mPos[p * 3 + 0] = src.vertices[i].px;
      mPos[p * 3 + 1] = src.vertices[i].py;
      mPos[p * 3 + 2] = src.vertices[i].pz;
   }
   mPrev = mPos;
   mRestPos = mPos;

   // One distance constraint per unique edge, at its rest length.
   std::set<std::pair<unsigned int, unsigned int>> seen;
   for (size_t t = 0; t + 2 < src.indices.size(); t += 3)
   {
      const unsigned int v[3] = { mWeld[src.indices[t]], mWeld[src.indices[t + 1]],
                                  mWeld[src.indices[t + 2]] };
      for (int e = 0; e < 3; e++)
      {
         const unsigned int a = v[e];
         const unsigned int b = v[(e + 1) % 3];
         if (a == b)
            continue;
         const auto key = std::minmax(a, b);
         if (!seen.insert({ key.first, key.second }).second)
            continue;
         const float dx = mPos[a * 3 + 0] - mPos[b * 3 + 0];
         const float dy = mPos[a * 3 + 1] - mPos[b * 3 + 1];
         const float dz = mPos[a * 3 + 2] - mPos[b * 3 + 2];
         mConstraints.push_back({ a, b, std::sqrt(dx*dx + dy*dy + dz*dz) });
      }
   }

   // Bending: where two triangles share an edge, a soft link between their far
   // corners resists the fold between them (the edge itself already holds).
   std::map<std::pair<unsigned int, unsigned int>, unsigned int> firstFar;
   std::set<std::pair<unsigned int, unsigned int>> bent;
   for (size_t t = 0; t + 2 < src.indices.size(); t += 3)
   {
      const unsigned int v[3] = { mWeld[src.indices[t]], mWeld[src.indices[t + 1]],
                                  mWeld[src.indices[t + 2]] };
      if (v[0] == v[1] || v[1] == v[2] || v[2] == v[0])
         continue;
      for (int e = 0; e < 3; e++)
      {
         const auto key = std::minmax(v[e], v[(e + 1) % 3]);
         const unsigned int far = v[(e + 2) % 3];
         const auto found = firstFar.find({ key.first, key.second });
         if (found == firstFar.end())
         {
            firstFar[{ key.first, key.second }] = far;
            continue;
         }
         const unsigned int a = found->second, b = far;
         const auto pair = std::minmax(a, b);
         if (a == b || !bent.insert({ pair.first, pair.second }).second)
            continue;
         const float dx = mPos[a * 3 + 0] - mPos[b * 3 + 0];
         const float dy = mPos[a * 3 + 1] - mPos[b * 3 + 1];
         const float dz = mPos[a * 3 + 2] - mPos[b * 3 + 2];
         mBends.push_back({ a, b, std::sqrt(dx*dx + dy*dy + dz*dz) });
      }
   }

   // Pinning is expressed against the rest bounding box, so it means the same
   // thing whatever mesh is patched in.
   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   for (size_t p = 0; p < pointCount; p++)
   {
      for (int k = 0; k < 3; k++)
      {
         lo[k] = std::min(lo[k], mRestPos[p * 3 + k]);
         hi[k] = std::max(hi[k], mRestPos[p * 3 + k]);
      }
   }
   const float epsX = std::max(1e-4f, (hi[0] - lo[0]) * 0.02f);
   const float epsY = std::max(1e-4f, (hi[1] - lo[1]) * 0.02f);
   const float epsZ = std::max(1e-4f, (hi[2] - lo[2]) * 0.02f);

   for (size_t p = 0; p < pointCount; p++)
   {
      const float x = mRestPos[p * 3 + 0];
      const float y = mRestPos[p * 3 + 1];
      const float z = mRestPos[p * 3 + 2];
      switch (pinMode)
      {
         case kPinTop:
            if (y >= hi[1] - epsY)
               mPinned[p] = 1;
            break;
         case kPinCorners:
            if ((x <= lo[0] + epsX || x >= hi[0] - epsX) &&
                (z <= lo[2] + epsZ || z >= hi[2] - epsZ) &&
                (y >= hi[1] - epsY || (hi[1] - lo[1]) < epsY))
               mPinned[p] = 1;
            break;
         case kPinEdges:
            if (x <= lo[0] + epsX || x >= hi[0] - epsX ||
                z <= lo[2] + epsZ || z >= hi[2] - epsZ)
               mPinned[p] = 1;
            break;
         case kPinNone:
         default:
            break;
      }
   }

   // Each link's share of its correction, fixed now that pinning is.
   for (std::vector<Constraint>* set : { &mConstraints, &mBends })
      for (Constraint& c : *set)
      {
         const bool aFixed = mPinned[c.a] != 0;
         const bool bFixed = mPinned[c.b] != 0;
         c.skip = aFixed && bFixed;
         c.shareA = aFixed ? 0.0f : (bFixed ? 1.0f : 0.5f);
         c.shareB = bFixed ? 0.0f : (aFixed ? 1.0f : 0.5f);
      }

   // Each point's triangles, one entry per corner on it, in triangle order.
   mPointTriStart.assign(pointCount + 1, 0);
   for (size_t i = 0; i < src.indices.size() - src.indices.size() % 3; i++)
      mPointTriStart[mWeld[src.indices[i]] + 1]++;
   for (size_t p = 0; p < pointCount; p++)
      mPointTriStart[p + 1] += mPointTriStart[p];
   mPointTris.assign(mPointTriStart[pointCount], 0);
   {
      std::vector<unsigned int> fill(mPointTriStart.begin(), mPointTriStart.end() - 1);
      for (size_t i = 0; i < src.indices.size() - src.indices.size() % 3; i++)
         mPointTris[fill[mWeld[src.indices[i]]]++] = (unsigned int)(i / 3);
   }
   mFaceNormals.assign((src.indices.size() / 3) * 3, 0.0f);

   mRevision = NextMeshRevision();
}

// parallelSolve: greedy colouring of each constraint set, in its own order, so
// no two links in a colour touch the same point and a colour can be solved on
// every core at once.
void ClothNode::BuildColours()
{
   mColoursBuilt = true;
   const size_t pointCount = mPinned.size();
   for (int set = 0; set < 2; set++)
   {
      const std::vector<Constraint>& links = set == 0 ? mConstraints : mBends;
      std::vector<unsigned long long> used(pointCount, 0);   // colours 0..63 taken at each point
      std::vector<std::vector<unsigned int>> colours;
      std::vector<unsigned int> overflow;                     // a point already in 64 colours
      for (size_t i = 0; i < links.size(); i++)
      {
         const Constraint& c = links[i];
         const unsigned long long taken = used[c.a] | used[c.b];
         if (taken == ~0ULL)
         {
            overflow.push_back((unsigned int)i);
            continue;
         }
         int colour = 0;
         while (taken & (1ULL << colour))
            colour++;
         used[c.a] |= 1ULL << colour;
         used[c.b] |= 1ULL << colour;
         if ((size_t)colour >= colours.size())
            colours.resize((size_t)colour + 1);
         colours[(size_t)colour].push_back((unsigned int)i);
      }
      mColourOrder[set].clear();
      mColourStart[set].assign(1, 0);
      for (const std::vector<unsigned int>& c : colours)
      {
         mColourOrder[set].insert(mColourOrder[set].end(), c.begin(), c.end());
         mColourStart[set].push_back((unsigned int)mColourOrder[set].size());
      }
      // Rare overflow links run one at a time, as one-link colours.
      for (unsigned int i : overflow)
      {
         mColourOrder[set].push_back(i);
         mColourStart[set].push_back((unsigned int)mColourOrder[set].size());
      }
   }
}

void ClothNode::Reset()
{
   mPos = mRestPos;
   mPrev = mRestPos;
   mAccumulator = 0.0f;
   mElapsed = 0.0f;
   mLastBeats = -1.0;

   for (size_t i = 0; i < mMesh.vertices.size() && i < mRest.vertices.size(); i++)
      mMesh.vertices[i] = mRest.vertices[i];
   mRevision = NextMeshRevision();
}

namespace
{
   // The nearest point to p on triangle abc (Ericson, Real-Time Collision
   // Detection, 5.1.5).
   void ClosestOnTriangle(const float* p, const float* a, const float* b, const float* c, float* out)
   {
      float ab[3], ac[3], ap[3];
      for (int k = 0; k < 3; k++) { ab[k] = b[k] - a[k]; ac[k] = c[k] - a[k]; ap[k] = p[k] - a[k]; }
      auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
      auto mix = [&](float v, float w)
      {
         for (int k = 0; k < 3; k++) out[k] = a[k] + ab[k] * v + ac[k] * w;
      };
      const float d1 = dot(ab, ap), d2 = dot(ac, ap);
      if (d1 <= 0.0f && d2 <= 0.0f) { mix(0, 0); return; }
      float bp[3];
      for (int k = 0; k < 3; k++) bp[k] = p[k] - b[k];
      const float d3 = dot(ab, bp), d4 = dot(ac, bp);
      if (d3 >= 0.0f && d4 <= d3) { mix(1, 0); return; }
      const float vc = d1 * d4 - d3 * d2;
      if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) { mix(d1 / (d1 - d3), 0); return; }
      float cp[3];
      for (int k = 0; k < 3; k++) cp[k] = p[k] - c[k];
      const float d5 = dot(ab, cp), d6 = dot(ac, cp);
      if (d6 >= 0.0f && d5 <= d6) { mix(0, 1); return; }
      const float vb = d5 * d2 - d1 * d6;
      if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) { mix(0, d2 / (d2 - d6)); return; }
      const float va = d3 * d6 - d5 * d4;
      if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
      {
         const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
         mix(1.0f - w, w);
         return;
      }
      const float denom = 1.0f / (va + vb + vc);
      mix(vb * denom, vc * denom);
   }

   long long ColliderCellKey(int x, int y, int z)
   {
      return ((long long)(x & 0x1FFFFF) << 42) | ((long long)(y & 0x1FFFFF) << 21) | (long long)(z & 0x1FFFFF);
   }
}

// The collider is held in the cloth's simulation space (the space mPos lives
// in, before this node's own position and scale), so the two meet where they
// are drawn. Rebuilt only when the collider's mesh, its transform or this
// node's transform changes; an animated collider is followed every frame.
void ClothNode::RefreshCollider()
{
   const Mat4 colModel = collider ? collider->GetModelMatrix() : Mat4::Identity();
   const Mat4 simModel = GetModelMatrix();
   const unsigned long long rev = collider ? collider->MeshRevision() : 0;
   if (mColSource == (const void*)collider && mColRevision == rev && mColModel == colModel &&
       mColSimModel == simModel)
      return;
   mColSource = collider;
   mColRevision = rev;
   mColModel = colModel;
   mColSimModel = simModel;
   mColTris.clear();
   mColNormals.clear();
   mColCellKeys.clear();
   mColCellStart.clear();
   mColCellCount.clear();
   mColCellTris.clear();
   mColTriBox.clear();
   mColRunBox.clear();
   mColCellRun.clear();
   mColHintTri.clear();
   mColHintCell.clear();
   mFastCollider = false;
   mColCellMask = 0;
   mCache.Clear();   // the keys were stepped against the old collider
   if (collider == nullptr)
      return;

   Mesh local;
   if (InstanceOnPointsNode* instancer = FindInstancer(collider))
      local = MeshOps::RealizeInstances(collider->GetMesh(), ResolveInstanceTransforms(collider, instancer), collider->GetInstanceGroupMatrix(), &instancer->InstanceColors(), 256);
   else
      local = collider->GetMesh();
   if (local.Empty())
      return;
   const Mesh m = MeshOps::Transform(local, Mat4::Multiply(Mat4::Inverse(simModel), colModel));

   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   double edgeSum = 0.0;
   for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
   {
      const Vertex* v[3] = { &m.vertices[m.indices[t]], &m.vertices[m.indices[t + 1]], &m.vertices[m.indices[t + 2]] };
      float tri[9];
      for (int i = 0; i < 3; i++)
      {
         tri[i * 3 + 0] = v[i]->px; tri[i * 3 + 1] = v[i]->py; tri[i * 3 + 2] = v[i]->pz;
      }
      const float e1[3] = { tri[3] - tri[0], tri[4] - tri[1], tri[5] - tri[2] };
      const float e2[3] = { tri[6] - tri[0], tri[7] - tri[1], tri[8] - tri[2] };
      float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
      const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (len < 1e-12f)
         continue;
      for (int k = 0; k < 3; k++) n[k] /= len;
      mColTris.insert(mColTris.end(), tri, tri + 9);
      mColNormals.insert(mColNormals.end(), n, n + 3);
      for (int i = 0; i < 9; i++)
      {
         lo[i % 3] = std::min(lo[i % 3], tri[i]);
         hi[i % 3] = std::max(hi[i % 3], tri[i]);
      }
      edgeSum += std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
   }
   const size_t triCount = mColTris.size() / 9;
   if (triCount == 0)
      return;
   const float diag = std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                (hi[2] - lo[2]) * (hi[2] - lo[2]));
   // A point this far inside is still pushed out the near side; deeper than
   // that it is more likely across a thin wall than through it.
   mColReach = std::max(diag * 0.1f, std::max(0.0f, colliderDistance) * 4.0f);
   mColCell = std::max(1e-4f, std::max((float)(edgeSum / (double)triCount) * 2.0f, mColReach));
   // (cell, triangle) pairs in the order the cells were filled, grouped by
   // cell with each cell's triangles still in that order.
   std::vector<std::pair<long long, unsigned int>> pairs;
   for (size_t t = 0; t < triCount; t++)
   {
      const float* tri = &mColTris[t * 9];
      int c0[3], c1[3];
      for (int k = 0; k < 3; k++)
      {
         const float a = std::min(tri[k], std::min(tri[3 + k], tri[6 + k])) - mColReach;
         const float b = std::max(tri[k], std::max(tri[3 + k], tri[6 + k])) + mColReach;
         c0[k] = (int)std::floor(a / mColCell);
         c1[k] = (int)std::floor(b / mColCell);
      }
      for (int x = c0[0]; x <= c1[0]; x++)
         for (int y = c0[1]; y <= c1[1]; y++)
            for (int z = c0[2]; z <= c1[2]; z++)
               pairs.push_back({ ColliderCellKey(x, y, z), (unsigned int)t });
   }
   std::stable_sort(pairs.begin(), pairs.end(),
                    [](const std::pair<long long, unsigned int>& a, const std::pair<long long, unsigned int>& b) { return a.first < b.first; });
   size_t cells = 0;
   for (size_t i = 0; i < pairs.size(); i++)
      if (i == 0 || pairs[i].first != pairs[i - 1].first)
         cells++;
   size_t slots = 16;
   while (slots < cells * 2)
      slots *= 2;
   mColCellMask = slots - 1;
   mColCellKeys.assign(slots, -1);
   mColCellStart.assign(slots, 0);
   mColCellCount.assign(slots, 0);
   mColCellTris.resize(pairs.size());
   for (size_t i = 0; i < pairs.size(); i++)
   {
      mColCellTris[i] = pairs[i].second;
      if (i > 0 && pairs[i].first == pairs[i - 1].first)
         continue;
      size_t slot = (size_t)(((unsigned long long)pairs[i].first * 0x9E3779B97F4A7C15ULL) >> 20) & mColCellMask;
      while (mColCellKeys[slot] != -1)
         slot = (slot + 1) & mColCellMask;
      mColCellKeys[slot] = pairs[i].first;
      mColCellStart[slot] = (unsigned int)i;
      size_t n = 1;
      while (i + n < pairs.size() && pairs[i + n].first == pairs[i].first)
         n++;
      mColCellCount[slot] = (unsigned int)n;
   }

   mColTriBox.resize(triCount * 6);
   for (size_t t = 0; t < triCount; t++)
   {
      const float* tri = &mColTris[t * 9];
      for (int k = 0; k < 3; k++)
      {
         mColTriBox[t * 6 + k] = std::min(tri[k], std::min(tri[3 + k], tri[6 + k]));
         mColTriBox[t * 6 + 3 + k] = std::max(tri[k], std::max(tri[3 + k], tri[6 + k]));
      }
   }
   mColCellRun.assign(slots, 0);
   for (size_t slot = 0; slot < slots; slot++)
   {
      const unsigned int n = mColCellCount[slot];
      mColCellRun[slot] = (unsigned int)(mColRunBox.size() / 6);
      for (unsigned int i = 0; i < n; i += kColRun)
      {
         float box[6] = { 1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f };
         for (unsigned int j = i; j < std::min(n, i + kColRun); j++)
         {
            const float* b = &mColTriBox[(size_t)mColCellTris[mColCellStart[slot] + j] * 6];
            for (int k = 0; k < 3; k++)
            {
               box[k] = std::min(box[k], b[k]);
               box[3 + k] = std::max(box[3 + k], b[3 + k]);
            }
         }
         mColRunBox.insert(mColRunBox.end(), box, box + 6);
      }
   }
   // Coordinates near the collider reach this far from the origin; a distance
   // worked out from them is off by a few float steps of that size.
   float far = mColReach + mColCell;
   for (int k = 0; k < 3; k++)
      far = std::max(far, std::max(std::fabs(lo[k]), std::fabs(hi[k])) + mColReach + mColCell);
   mColSlack = far * 2e-5f;
}

// The table slot holding `key`, or -1.
long long ClothNode::ColCellFind(long long key) const
{
   if (mColCellKeys.empty())
      return -1;
   size_t slot = (size_t)(((unsigned long long)key * 0x9E3779B97F4A7C15ULL) >> 20) & mColCellMask;
   for (;;)
   {
      const long long k = mColCellKeys[slot];
      if (k == key)
         return (long long)slot;
      if (k == -1)
         return -1;
      slot = (slot + 1) & mColCellMask;
   }
}

// Each free point nearer the collider than the distance, or just inside it,
// goes back out along the nearest triangle's side, and the contact's friction
// holds back its sliding the way the ground's does.
void ClothNode::Collide(size_t begin, size_t end)
{
   if (mColTris.empty())
      return;
   const float gap = std::max(0.0f, colliderDistance);
   const float mu = std::max(0.0f, colliderFriction);
   const float farthest = std::max(mColReach, gap);
   for (size_t p = begin; p < end; p++)
   {
      if (mPinned[p])
         continue;
      float* pos = &mPos[p * 3];
      const long long cell = ColCellFind(ColliderCellKey((int)std::floor(pos[0] / mColCell), (int)std::floor(pos[1] / mColCell),
                                                         (int)std::floor(pos[2] / mColCell)));
      if (cell < 0)
         continue;
      float best = 1e30f, bestPoint[3] = { 0, 0, 0 };
      unsigned int bestTri = 0;
      const unsigned int* cellTris = &mColCellTris[mColCellStart[(size_t)cell]];
      const unsigned int cellCount = mColCellCount[(size_t)cell];
      auto nearest = [&](unsigned int t, float* q)
      {
         const float* tri = &mColTris[(size_t)t * 9];
         ClosestOnTriangle(pos, tri, tri + 3, tri + 6, q);
         return (pos[0] - q[0]) * (pos[0] - q[0]) + (pos[1] - q[1]) * (pos[1] - q[1]) + (pos[2] - q[2]) * (pos[2] - q[2]);
      };
      auto boxDist2 = [&](const float* b)
      {
         const float x = std::max(0.0f, std::max(b[0] - pos[0], pos[0] - b[3]));
         const float y = std::max(0.0f, std::max(b[1] - pos[1], pos[1] - b[4]));
         const float z = std::max(0.0f, std::max(b[2] - pos[2], pos[2] - b[5]));
         return x * x + y * y + z * z;
      };
      auto widen = [&](float d) { return (d + mColSlack) * (d + mColSlack); };
      // Nothing past the reach or the gap has any effect (see below), and the
      // answer is no farther than the triangle that won last time. Boxes
      // beyond that are skipped; the rest are walked in the list's order, so
      // a tie still goes to the first.
      float limit = widen(farthest);
      if (mColHintCell[p] == (unsigned int)cell)
      {
         float q[3];
         limit = std::min(limit, widen(std::sqrt(nearest(mColHintTri[p], q))));
      }
      const float* runBox = &mColRunBox[(size_t)mColCellRun[(size_t)cell] * 6];
      for (unsigned int first = 0; first < cellCount; first += kColRun, runBox += 6)
      {
         if (boxDist2(runBox) > limit)
            continue;
         const unsigned int last = std::min(cellCount, first + kColRun);
         for (unsigned int ci = first; ci < last; ci++)
         {
            const unsigned int t = cellTris[ci];
            if (boxDist2(&mColTriBox[(size_t)t * 6]) > limit)
               continue;
            float q[3];
            const float d2 = nearest(t, q);
            if (d2 < best)
            {
               best = d2;
               bestTri = t;
               bestPoint[0] = q[0]; bestPoint[1] = q[1]; bestPoint[2] = q[2];
               limit = std::min(limit, widen(std::sqrt(d2)));
            }
         }
      }
      if (best >= 1e30f)
         continue;
      mColHintTri[p] = bestTri;
      mColHintCell[p] = (unsigned int)cell;
      const float* n = &mColNormals[(size_t)bestTri * 3];
      const float side = (pos[0] - bestPoint[0]) * n[0] + (pos[1] - bestPoint[1]) * n[1] + (pos[2] - bestPoint[2]) * n[2];
      const float dist = std::sqrt(best);
      const bool inside = side < 0.0f;
      if (inside ? dist > mColReach : dist >= gap)
         continue;
      // Out along the face normal to the surface, then the gap off it.
      const float push = gap - side;
      float* prev = &mPrev[p * 3];
      for (int k = 0; k < 3; k++)
         pos[k] += n[k] * push;
      // Coulomb friction on this step's sliding: prev is where the point
      // started the step, so pos - prev is the move. The contact holds back
      // up to mu times the push it just took, all of it when the slide is
      // smaller than that (static), so a sheet can catch on a surface.
      float d[3] = { pos[0] - prev[0], pos[1] - prev[1], pos[2] - prev[2] };
      const float dn = d[0] * n[0] + d[1] * n[1] + d[2] * n[2];
      float t[3] = { d[0] - n[0] * dn, d[1] - n[1] * dn, d[2] - n[2] * dn };
      const float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
      const float hold = tl > 1e-9f ? std::min(1.0f, mu * push / tl) : 0.0f;
      for (int k = 0; k < 3; k++)
      {
         pos[k] -= t[k] * hold;
         t[k] *= 1.0f - hold;
      }
      // Velocity is pos - prev: drop its inward part, keep the slide that is left.
      const float vn = std::max(0.0f, dn);
      for (int k = 0; k < 3; k++)
         prev[k] = pos[k] - n[k] * vn - t[k];
   }
}

// Below about this many points a loop runs on one core: waking the pool
// costs more than it saves.
static constexpr size_t kClothMinPerSlice = 2048;

// One pass over a run of distance links, in order: each moves its two ends
// toward its rest length. A pinned endpoint takes none of the correction, so
// the free end absorbs all of it rather than dragging the pin.
template <typename Link>
static void ProjectLinks(const Link* links, size_t count, float* pos, float k)
{
   for (size_t i = 0; i < count; i++)
   {
      const Link& c = links[i];
      if (c.skip)
         continue;
      float* a = pos + (size_t)c.a * 3;
      float* b = pos + (size_t)c.b * 3;
      const float dx = b[0] - a[0];
      const float dy = b[1] - a[1];
      const float dz = b[2] - a[2];
      const float len = std::sqrt(dx*dx + dy*dy + dz*dz);
      if (len < 1e-6f)
         continue;
      const float correction = (len - c.rest) / len * k;
      a[0] += dx * correction * c.shareA;
      a[1] += dy * correction * c.shareA;
      a[2] += dz * correction * c.shareA;
      b[0] -= dx * correction * c.shareB;
      b[1] -= dy * correction * c.shareB;
      b[2] -= dz * correction * c.shareB;
   }
}

// Works out, for each block of each set, how far every other set must have got
// before the block can run: past the last item that shares a point with this
// block or any before it.
void ClothNode::BuildPipeline()
{
   mPipeBuilt = true;
   const size_t points = mPos.size() / 3;
   const size_t count[3] = { mConstraints.size(), mBends.size(), points };
   auto ends = [&](int set, size_t i, unsigned int& a, unsigned int& b)
   {
      if (set == 2) { a = b = (unsigned int)i; return; }
      const Constraint& c = set == 0 ? mConstraints[i] : mBends[i];
      a = c.a;
      b = c.b;
   };
   std::vector<size_t> last[3];   // per point: one past the last item of the set touching it
   for (int y = 0; y < 3; y++)
   {
      last[y].assign(points, 0);
      for (size_t i = 0; i < count[y]; i++)
      {
         unsigned int a, b;
         ends(y, i, a, b);
         last[y][a] = last[y][b] = i + 1;
      }
   }
   for (int x = 0; x < 3; x++)
      for (int y = 0; y < 3; y++)
      {
         std::vector<size_t>& need = mPipeNeed[x][y];
         need.assign((count[x] + kPipeBlock - 1) / kPipeBlock, 0);
         size_t most = 0;
         for (size_t i = 0; i < count[x]; i++)
         {
            unsigned int a, b;
            ends(x, i, a, b);
            most = std::max(most, std::max(last[y][a], last[y][b]));
            need[i / kPipeBlock] = most;
         }
      }
   // How far a pass trails the one before it, on average, as a share of the
   // list. Links in a scattered order touch points all over, so each pass
   // would wait for nearly all of the last one.
   const std::vector<size_t>& own = mPipeNeed[0][0];
   double trail = 0.0;
   for (size_t i = 0; i < own.size(); i++)
      trail += (double)own[i] - (double)(i * kPipeBlock);
   mPipeWorth = !own.empty() && trail / (double)own.size() < 0.2 * (double)count[0];
}

// Gauss-Seidel in the usual order, bit for bit, with passes overlapping.
void ClothNode::SolvePipelined(int passes, const float* k, float pull)
{
   int kinds[3], kindCount = 0;
   if (k[0] > 0.0f && !mConstraints.empty()) kinds[kindCount++] = 0;
   if (k[1] > 0.0f && !mBends.empty()) kinds[kindCount++] = 1;
   if (pull > 0.0f) kinds[kindCount++] = 2;
   if (kindCount == 0)
      return;
   const float dt = kFixedStep;
   const size_t sizes[3] = { mConstraints.size(), mBends.size(), mPos.size() / 3 };
   size_t count[3];
   for (int x = 0; x < kindCount; x++)
      count[x] = sizes[kinds[x]];
   SimThreads::Pipeline(passes, kindCount, count, kPipeBlock,
      [&](int x, int y, size_t block) { return mPipeNeed[kinds[x]][kinds[y]][block]; },
      [&](int x, size_t begin, size_t end)
      {
         const int set = kinds[x];
         if (set < 2)
         {
            ProjectLinks((set == 0 ? mConstraints.data() : mBends.data()) + begin, end - begin, mPos.data(), k[set]);
            return;
         }
         for (size_t p = begin; p < end; p++)
         {
            if (mPinned[p])
               continue;
            for (int c = 0; c < 3; c++)
               mPos[p * 3 + c] += (mRestPos[p * 3 + c] - mPos[p * 3 + c]) * pull * dt;
         }
      });
}

void ClothNode::Step(float dt, float elapsed)
{
   const size_t pointCount = mPinned.size();
   if (pointCount == 0)
      return;

   const float invMass = 1.0f / std::max(0.01f, mass);
   // Verlet: velocity is implied by the gap between this position and the last,
   // which is what lets a constraint projection double as a velocity change.
   const bool windy = !mFields.empty();
   const simshared::WindUse use = SimForces::Use(mFields, elapsed, posX, posY, posZ, uniformScale);
   const float retain = std::max(0.0f, 1.0f - damping);

   // Every point moves on its own here (wind turbulence reads only that
   // point's position), so slices run on separate cores with the same result.
   SimThreads::ParallelFor(pointCount, kClothMinPerSlice, [&](size_t begin, size_t end)
   {
      for (size_t p = begin; p < end; p++)
      {
         if (mPinned[p])
         {
            mPrev[p * 3 + 0] = mPos[p * 3 + 0];
            mPrev[p * 3 + 1] = mPos[p * 3 + 1];
            mPrev[p * 3 + 2] = mPos[p * 3 + 2];
            continue;
         }

         // Wind is a force, so a heavier cloth moves less; gravity is an
         // acceleration and pulls every mass the same.
         float ax = windX;
         float ay = windY;
         float az = windZ;

         if (windTurbulence > 0.0f)
         {
            const float x = mPos[p * 3 + 0], y = mPos[p * 3 + 1], z = mPos[p * 3 + 2];
            ax += Noise3(x + elapsed, y, z) * windTurbulence;
            ay += Noise3(y, z + elapsed, x) * windTurbulence;
            az += Noise3(z, x, y + elapsed) * windTurbulence;
         }
         if (windy)
         {
            const simshared::float3 w = simshared::windAt(mFields.data(), use, simshared::float3(mPos[p * 3 + 0], mPos[p * 3 + 1], mPos[p * 3 + 2]));
            ax += w.x;
            ay += w.y;
            az += w.z;
         }
         ax = ax * invMass + gravityX;
         ay = ay * invMass + gravityY;
         az = az * invMass + gravityZ;

         for (int k = 0; k < 3; k++)
         {
            const float accel = (k == 0) ? ax : (k == 1) ? ay : az;
            const float current = mPos[p * 3 + k];
            const float velocity = (current - mPrev[p * 3 + k]) * retain;
            mPrev[p * 3 + k] = current;
            mPos[p * 3 + k] = current + velocity + accel * dt * dt;
         }
      }
   });

   // Gauss-Seidel constraint projection. More iterations means a stiffer,
   // less stretchy cloth; this is the knob that actually controls stiffness.
   const int passes = std::max(1, std::min(iterations, 40));
   const float stretchK = std::max(0.0f, std::min(stiffness, 1.0f));
   // Bending is far softer than stretch in real fabric; squaring the knob
   // spreads the useful range (silk to felt) across its travel.
   const float bendK = stretchK * std::pow(std::max(0.0f, std::min(bending, 1.0f)), 2.0f);
   const bool parallel = parallelSolve && pointCount >= kClothMinPerSlice;
   if (parallel && !mColoursBuilt)
      BuildColours();
   // The same solve in the same order, with later passes started before
   // earlier ones have finished wherever they touch different points.
   bool pipelined = false;
   if (!parallel && passes > 1 && pointCount >= 1024 && SimThreads::FastTeam() > 1)
   {
      if (!mPipeBuilt)
         BuildPipeline();
      if (mPipeWorth)
      {
         const float k[2] = { stretchK, bendK };
         SolvePipelined(passes, k, shapeRetention > 0.0f ? std::min(1.0f, shapeRetention) * 0.5f : 0.0f);
         pipelined = true;
      }
   }
   for (int pass = 0; pass < passes && !pipelined; pass++)
   {
      if (parallel)
      {
         if (stretchK > 0.0f)
            SolveLinks(0, stretchK);
         if (bendK > 0.0f)
            SolveLinks(1, bendK);
      }
      for (int set = 0; set < 2 && !parallel; set++)
      {
         const float k = set == 0 ? stretchK : bendK;
         if (k <= 0.0f)
            continue;
         const std::vector<Constraint>& links = set == 0 ? mConstraints : mBends;
         ProjectLinks(links.data(), links.size(), mPos.data(), k);
      }

      if (shapeRetention > 0.0f)
      {
         const float pull = std::min(1.0f, shapeRetention) * 0.5f;
         SimThreads::ParallelFor(pointCount, kClothMinPerSlice * 4, [&](size_t begin, size_t end)
         {
            for (size_t p = begin; p < end; p++)
            {
               if (mPinned[p])
                  continue;
               for (int c = 0; c < 3; c++)
                  mPos[p * 3 + c] += (mRestPos[p * 3 + c] - mPos[p * 3 + c]) * pull * dt;
            }
         });
      }
   }

   // The collider, then the ground: each point on its own again.
   if (!mColTris.empty() && mColHintTri.size() != pointCount)
   {
      mColHintTri.assign(pointCount, 0);
      mColHintCell.assign(pointCount, 0xFFFFFFFFu);
   }
   SimThreads::ParallelFor(pointCount, kClothMinPerSlice / 4, [&](size_t begin, size_t end)
   {
      Collide(begin, end);
      if (!groundEnabled)
         return;
      for (size_t p = begin; p < end; p++)
      {
         if (mPinned[p] || mPos[p * 3 + 1] >= groundHeight)
            continue;
         mPos[p * 3 + 1] = groundHeight;
         // Reflecting the previous position is what turns a position fix into
         // a bounce, since velocity here is just the gap between the two.
         const float vy = mPrev[p * 3 + 1] - mPos[p * 3 + 1];
         mPrev[p * 3 + 1] = mPos[p * 3 + 1] - vy * std::max(0.0f, std::min(bounce, 1.0f));
         const float slide = std::max(0.0f, 1.0f - friction);
         mPrev[p * 3 + 0] = mPos[p * 3 + 0] - (mPos[p * 3 + 0] - mPrev[p * 3 + 0]) * slide;
         mPrev[p * 3 + 2] = mPos[p * 3 + 2] - (mPos[p * 3 + 2] - mPrev[p * 3 + 2]) * slide;
      }
   });
}

// parallelSolve: one set's colours in turn, each colour's links split across
// the cores, with a barrier between colours, all in one wake of the pool. The
// links in a colour share no points, so they never write the same place.
void ClothNode::SolveLinks(int set, float k)
{
   const std::vector<Constraint>& links = set == 0 ? mConstraints : mBends;
   const std::vector<unsigned int>& order = mColourOrder[set];
   const std::vector<unsigned int>& start = mColourStart[set];
   const int phases = (int)start.size() - 1;
   if (phases <= 0)
      return;
   SimThreads::ParallelPhases(phases,
      [&](int phase) { return (size_t)(start[(size_t)phase + 1] - start[(size_t)phase]); },
      [&](int phase, size_t begin, size_t end) {
         const unsigned int* run = &order[start[(size_t)phase]];
         for (size_t i = begin; i < end; i++)
         {
            const Constraint& c = links[run[i]];
            if (c.skip)
               continue;
            const float dx = mPos[c.b * 3 + 0] - mPos[c.a * 3 + 0];
            const float dy = mPos[c.b * 3 + 1] - mPos[c.a * 3 + 1];
            const float dz = mPos[c.b * 3 + 2] - mPos[c.a * 3 + 2];
            const float len = std::sqrt(dx*dx + dy*dy + dz*dz);
            if (len < 1e-6f)
               continue;
            const float correction = (len - c.rest) / len * k;
            mPos[c.a * 3 + 0] += dx * correction * c.shareA;
            mPos[c.a * 3 + 1] += dy * correction * c.shareA;
            mPos[c.a * 3 + 2] += dz * correction * c.shareA;
            mPos[c.b * 3 + 0] -= dx * correction * c.shareB;
            mPos[c.b * 3 + 1] -= dy * correction * c.shareB;
            mPos[c.b * 3 + 2] -= dz * correction * c.shareB;
         }
      });
}

// Fixed steps for `dt` seconds of transport. A plain frame is capped at
// kMaxCatchUp (a stall drops time); a catch-up from a cache key covers up to
// the key spacing.
int ClothNode::Advance(float dt)
{
   mAccumulator += dt;
   int steps = 0;
   const int maxSteps = (int)(std::max(dt, kMaxCatchUp) / kFixedStep) + 1;
   mFastNormals = false;
   if (solver == kSolverFast)
   {
      float left = mAccumulator;
      int want = 0;
      for (; left >= kFixedStep && want < maxSteps; left -= kFixedStep)
         want++;
      if (want == 0)
         return 0;
      if (RunFast(want))
      {
         mAccumulator = left;
         return want;
      }
   }
   while (mAccumulator >= kFixedStep && steps < maxSteps)
   {
      mElapsed += kFixedStep;
      Step(kFixedStep, mElapsed);
      mAccumulator -= kFixedStep;
      steps++;
   }
   return steps;
}

// The fast solver's share of a frame: every step in one go. False when it
// cannot run here, and the classic solver takes the frame instead.
bool ClothNode::RunFast(int steps)
{
   if (mPinned.empty())
      return false;
   if (!mFast)
   {
      mFast = std::make_unique<ClothSolver>();
      mFastSheet = mFastCollider = false;
   }
   if (!mFastSheet)
   {
      if (!mColoursBuilt)
         BuildColours();
      std::vector<ClothSolver::Link> links[2];
      std::vector<unsigned int> starts[2];
      for (int set = 0; set < 2; set++)
      {
         const std::vector<Constraint>& from = set == 0 ? mConstraints : mBends;
         starts[set].push_back(0);
         for (size_t c = 0; c + 1 < mColourStart[set].size(); c++)
         {
            for (unsigned int i = mColourStart[set][c]; i < mColourStart[set][c + 1]; i++)
            {
               const Constraint& l = from[mColourOrder[set][i]];
               if (!l.skip)
                  links[set].push_back({ l.a, l.b, l.rest, 0.0f });
            }
            if (links[set].size() > starts[set].back())
               starts[set].push_back((unsigned int)links[set].size());
         }
      }
      std::vector<unsigned int> triPoints(mMesh.indices.size());
      for (size_t i = 0; i < triPoints.size(); i++)
         triPoints[i] = mWeld[mMesh.indices[i]];
      mFast->SetSheet(mRestPos, mPinned, links, starts, triPoints, mPointTriStart, mPointTris);
      mFastSheet = true;
   }
   if (!mFastCollider)
   {
      mFast->SetCollider(mColTris, mColNormals, mColReach, colliderDistance);
      mFastCollider = true;
   }
   ClothSolver::Settings s;
   s.substeps = iterations;
   s.stretch = stiffness;
   s.bend = std::max(0.0f, std::min(stiffness, 1.0f)) * std::pow(std::max(0.0f, std::min(bending, 1.0f)), 2.0f);
   s.damping = damping;
   s.invMass = 1.0f / std::max(0.01f, mass);
   s.pull = shapeRetention > 0.0f ? std::min(1.0f, shapeRetention) * 0.5f * (float)std::max(1, std::min(iterations, 40)) : 0.0f;
   s.gravity[0] = gravityX; s.gravity[1] = gravityY; s.gravity[2] = gravityZ;
   s.wind[0] = windX; s.wind[1] = windY; s.wind[2] = windZ;
   s.turbulence = std::max(0.0f, windTurbulence);
   s.fields = mFields.empty() ? nullptr : &mFields;
   s.place[0] = posX; s.place[1] = posY; s.place[2] = posZ; s.place[3] = uniformScale;
   s.ground = groundEnabled;
   s.groundHeight = groundHeight;
   s.bounce = bounce;
   s.friction = friction;
   s.gap = colliderDistance;
   s.reach = mColReach;
   s.colliderFriction = colliderFriction;
   if (!mFast->Run(mPos, mPrev, mNormalScratch, steps, kFixedStep, mElapsed, s))
      return false;
   for (int i = 0; i < steps; i++)
      mElapsed += kFixedStep;
   mFastNormals = true;
   return true;
}

const std::vector<std::string>& ClothNode::SolverNames()
{
   static const std::vector<std::string> kNames = { "Classic", "Fast" };
   return kNames;
}

// Write the simulated points back out through the weld map, so split
// vertices move together and the seams stay closed, then the smooth normals.
//
// The normals are the ones MeshOps::RecalculateNormals gives (each face's
// area-weighted normal summed onto every corner of a welded point, in
// triangle order, then normalised), worked out on the welded points the
// solver already has instead of welding the whole mesh again by position
// every frame, and without copying the mesh. The one difference: that pass
// would also weld two separate cloth points that happen to come within
// 0.00001 of each other, which here keep their own normals.
void ClothNode::WriteMesh()
{
   const size_t vertexCount = mMesh.vertices.size();
   SimThreads::ParallelFor(vertexCount, kClothMinPerSlice * 2, [&](size_t begin, size_t end)
   {
      for (size_t i = begin; i < end; i++)
      {
         const unsigned int p = mWeld[i];
         mMesh.vertices[i].px = mPos[p * 3 + 0];
         mMesh.vertices[i].py = mPos[p * 3 + 1];
         mMesh.vertices[i].pz = mPos[p * 3 + 2];
      }
   });
   std::vector<float>& acc = mNormalScratch;
   if (!mFastNormals)
   {
      const size_t triCount = mMesh.indices.size() / 3;
      if (mFaceNormals.size() != triCount * 3)
         mFaceNormals.assign(triCount * 3, 0.0f);
      SimThreads::ParallelFor(triCount, kClothMinPerSlice * 2, [&](size_t begin, size_t end)
      {
         for (size_t t = begin; t < end; t++)
         {
            const Vertex& a = mMesh.vertices[mMesh.indices[t * 3]];
            const Vertex& b = mMesh.vertices[mMesh.indices[t * 3 + 1]];
            const Vertex& c = mMesh.vertices[mMesh.indices[t * 3 + 2]];
            const float ux = b.px - a.px, uy = b.py - a.py, uz = b.pz - a.pz;
            const float vx = c.px - a.px, vy = c.py - a.py, vz = c.pz - a.pz;
            const float nx = uy*vz - uz*vy, ny = uz*vx - ux*vz, nz = ux*vy - uy*vx;
            mFaceNormals[t * 3 + 0] = nx;
            mFaceNormals[t * 3 + 1] = ny;
            mFaceNormals[t * 3 + 2] = nz;
         }
      });
      const size_t pointCount = mPinned.size();
      acc.resize(pointCount * 3);
      SimThreads::ParallelFor(pointCount, kClothMinPerSlice * 2, [&](size_t begin, size_t end)
      {
         for (size_t p = begin; p < end; p++)
         {
            float nx = 0.0f, ny = 0.0f, nz = 0.0f;
            for (unsigned int e = mPointTriStart[p]; e < mPointTriStart[p + 1]; e++)
            {
               const float* fn = &mFaceNormals[(size_t)mPointTris[e] * 3];
               nx += fn[0]; ny += fn[1]; nz += fn[2];
            }
            const float len = std::sqrt(nx*nx + ny*ny + nz*nz);
            if (len > 1e-8f) { nx /= len; ny /= len; nz /= len; }
            acc[p * 3 + 0] = nx; acc[p * 3 + 1] = ny; acc[p * 3 + 2] = nz;
         }
      });
   }
   SimThreads::ParallelFor(vertexCount, kClothMinPerSlice * 2, [&](size_t begin, size_t end)
   {
      for (size_t i = begin; i < end; i++)
      {
         const unsigned int p = mWeld[i];
         mMesh.vertices[i].nx = acc[p * 3 + 0];
         mMesh.vertices[i].ny = acc[p * 3 + 1];
         mMesh.vertices[i].nz = acc[p * 3 + 2];
      }
   });
   mRevision = NextMeshRevision();
}

bool ClothNode::TakeKey(double seconds)
{
   if (!mCache.Wants(seconds))
      return false;
   ClothState st;
   st.pos = mPos;
   st.prev = mPrev;
   st.elapsed = mElapsed;
   st.accumulator = mAccumulator;
   const size_t bytes = (st.pos.size() + st.prev.size()) * sizeof(float) + sizeof(ClothState);
   mCache.Add(seconds, std::move(st), bytes);
   return true;
}

bool ClothNode::RestoreKey(double seconds)
{
   const auto* key = mCache.AtOrBefore(seconds);
   if (key == nullptr || key->state.pos.size() != mPos.size())
      return false;
   mPos = key->state.pos;
   mPrev = key->state.prev;
   mElapsed = key->state.elapsed;
   mAccumulator = key->state.accumulator;
   const double remain = seconds - key->seconds;
   if (remain > 0.0)
      Advance((float)remain);
   WriteMesh();
   return true;
}

Mat4 ClothNode::GetModelMatrix() const
{
   if (bypassed)
      return input ? input->GetModelMatrix() : Mat4::Identity();
   Mat4 m = Mat4::Scale(uniformScale, uniformScale, uniformScale);
   return Mat4::Multiply(Mat4::Translation(posX, posY, posZ), m);
}

Material ClothNode::GetMaterial() const
{
   if (bypassed)
      return input ? input->GetMaterial() : Material();
   if (inheritMaterial && input != nullptr)
      return input->GetMaterial();

   Material m;
   m.color[0] = color[0]; m.color[1] = color[1]; m.color[2] = color[2];
   m.metallic = metallic;
   m.roughness = roughness;
   m.opacity = opacity;
   m.shading = shading;
   m.emissionColor[0] = emissionColor[0];
   m.emissionColor[1] = emissionColor[1];
   m.emissionColor[2] = emissionColor[2];
   m.emission = emission;
   m.ior = ior;
   m.transmission = transmission;
   m.transmissionRoughness = transmissionRoughness;
   m.specular = specular;
   m.clearcoat = clearcoat;
   m.clearcoatRoughness = clearcoatRoughness;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   return m;
}

unsigned long long ClothNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int ClothNode::GetSurfaceTexture()
{
   return input ? input->GetSurfaceTexture() : 0;
}

void ClothNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   if (auto* upstream = dynamic_cast<INode*>(input))
      upstream->CookIfNeeded(frameId);
   if (auto* upstream = dynamic_cast<INode*>(collider))
      upstream->CookIfNeeded(frameId);
   SimForces::Collect(windSource, frameId, mFields);

   // Bypassed: forward the upstream mesh untouched (see GetMesh()) and do not
   // step the solver - no point spending the CPU on a simulation nothing is
   // reading, and kMaxCatchUp already bounds the dt jump on resume the same
   // way a long-paused transport does.
   if (bypassed)
   {
      mCookWarning.clear();
      return;
   }
   mCookWarning = DescribeGeometryMismatch(input, GeometryRequirement::kMeshSurface);

   // The rest state is rebuilt when the incoming *topology* changes: a
   // different vertex/index count invalidates every constraint index. A mesh
   // revision bump with the same counts (the input just moved its vertices -
   // a Transform, a Displace, an animated texture driving one) is left alone,
   // so the simulation keeps draping instead of snapping back to rest every
   // time its upstream re-cooks.
   const unsigned long long upstreamRevision = input ? input->MeshRevision() : 0;
   const Mat4 inputModel = input ? input->GetModelMatrix() : Mat4::Identity();
   size_t vertexCount = 0, indexCount = 0;
   InstanceOnPointsNode* instancer = input ? FindInstancer(input) : nullptr;
   if (instancer != nullptr)
   {
      const std::vector<Mat4>& xforms = ResolveInstanceTransforms(input, instancer);
      const size_t instCount = std::min((size_t)256, xforms.size());
      const Mesh& peek = input->GetMesh();
      vertexCount = peek.vertices.size() * instCount;
      indexCount = peek.indices.size() * instCount;
   }
   else if (input != nullptr)
   {
      const Mesh& peek = input->GetMesh();
      vertexCount = peek.vertices.size();
      indexCount = peek.indices.size();
   }
   const bool topologyChanged = vertexCount != mBuiltVertexCount || indexCount != mBuiltIndexCount;
   if (!mHasBuilt || mBuiltInput != (const void*)input ||
       (mBuiltUpstream != upstreamRevision && topologyChanged) ||
       mBuiltPinMode != pinMode || !(mBuiltInputModel == inputModel))
   {
      RebuildFromInput();
      mBuiltInput = input;
      mBuiltUpstream = upstreamRevision;
      mBuiltPinMode = pinMode;
      mBuiltInputModel = inputModel;
      mBuiltVertexCount = vertexCount;
      mBuiltIndexCount = indexCount;
      mHasBuilt = true;
      mLastBeats = -1.0;
      mElapsed = 0.0f;
      mAccumulator = 0.0f;
   }
   else
   {
      // Topology held but the upstream still re-cooked (new positions, or just
      // a re-evaluation with nothing to report) - track its revision so the
      // next real topology change is still detected correctly.
      mBuiltUpstream = upstreamRevision;
   }

   if (mPinned.empty())
      return;
   RefreshCollider();

   // Keys stay good while nothing that shapes the run moves.
   if (useCache)
   {
      const unsigned long long params = SimParamHash::Of(*this) ^ SimForces::Hash(mFields);
      if (params != mCacheParams)
      {
         mCache.Clear();
         mCacheParams = params;
      }
   }
   else if (!mCache.Empty())
      mCache.Clear();

   const double beats = Transport::Instance().Beats();
   const float bpm = std::max(1.0f, Transport::Instance().Tempo());
   const double now = beats * 60.0 / (double)bpm;

   if (mLastBeats < 0.0 || beats < mLastBeats)
   {
      // Put back: resume from the nearest key at or before the playhead, as
      // the run played; with no key, start over from rest at the playhead.
      if (useCache && mLastBeats >= 0.0 && RestoreKey(now))
      {
         mLastBeats = beats;
         return;
      }
      Reset();
      mLastBeats = beats;
      return;
   }

   const double deltaBeats = beats - mLastBeats;
   const double prevSeconds = mLastBeats * 60.0 / (double)bpm;
   mLastBeats = beats;
   float dt = (float)(deltaBeats * 60.0 / (double)bpm);
   if (dt <= 0.0f)
      return; // paused
   // A jump forward past what one frame may catch up lands on a key when the
   // run has already been there.
   if (useCache && dt > kMaxCatchUp)
   {
      const auto* key = mCache.AtOrBefore(now);
      if (key != nullptr && key->seconds > prevSeconds && RestoreKey(now))
         return;
   }
   dt = std::min(dt, kMaxCatchUp);

   if (Advance(dt) == 0)
      return;   // no whole step yet

   WriteMesh();
   if (useCache)
      TakeKey(now);
}
