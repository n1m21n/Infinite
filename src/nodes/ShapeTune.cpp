#include "ShapeTune.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "nodes/AudioEffectNode.h"
#include "nodes/FieldElementNode.h"
#include "nodes/Geometry3DNodes.h"
#include "nodes/GeometryOpNodes.h"
#include "nodes/ModelSourceNode.h"

namespace
{
   constexpr int kMaxVars = 6;
   constexpr int kMaxEvals = 160;
   constexpr int kSearchVertices = 1200; // the search solves a coarser mesh; the result is checked at full size

   void Add(std::vector<ShapeTune::Var>& out, float& v, float lo, float hi, const std::string& name)
   {
      if ((int)out.size() < kMaxVars)
         out.push_back({ &v, std::min(lo, v), std::max(hi, v), name });
   }

   float Halton(int index, int base)
   {
      float f = 1.0f, r = 0.0f;
      for (int i = index; i > 0; i /= base)
      {
         f /= (float)base;
         r += f * (float)(i % base);
      }
      return r;
   }
}

std::vector<ShapeTune::Var> ShapeTune::Variables(IGeometrySource* geo)
{
   std::vector<Var> out;
   for (int depth = 0; geo && depth < 8; depth++, geo = geo->PassthroughSource())
   {
      if (auto* g = dynamic_cast<GeometryNode*>(geo))
      {
         // The sliders of the shapes that have one (GeometryParams.cpp).
         switch (g->shape)
         {
            case 4: case 7: case 8: case 9: case 12: case 18: Add(out, g->tubeRadius, 0.02f, 0.95f, "tube"); break;
            case 13:
               Add(out, g->superN2, 0.1f, 8.0f, "n2");
               Add(out, g->superN3, 0.1f, 8.0f, "n3");
               Add(out, g->superP2, 0.1f, 8.0f, "p2");
               Add(out, g->superP3, 0.1f, 8.0f, "p3");
               break;
            case 17: Add(out, g->tubeRadius, 0.0f, 0.99f, "corner radius"); break;
            case 20:
               Add(out, g->tubeRadius, 0.02f, 0.95f, "depth");
               Add(out, g->superN2, 0.1f, 2.0f, "tooth depth");
               break;
            case 21:
               Add(out, g->tubeRadius, 0.02f, 0.95f, "depth");
               Add(out, g->superN2, 0.1f, 1.9f, "inner ratio");
               break;
            case 22: Add(out, g->discInner, 0.0f, 0.98f, "inner radius"); break;
            case 23:
               Add(out, g->tubeRadius, 0.02f, 0.8f, "shaft radius");
               Add(out, g->superN2, 0.15f, 2.5f, "head length");
               break;
            default: break;
         }
      }
      else if (auto* op = dynamic_cast<GeometryOpNode*>(geo))
      {
         if (!op->bypassed && op->op == GeometryOpNode::kTransform && !op->selectionOnly)
         {
            Add(out, op->scaleX, 0.25f, 4.0f, "scale x");
            Add(out, op->scaleY, 0.25f, 4.0f, "scale y");
            Add(out, op->scaleZ, 0.25f, 4.0f, "scale z");
         }
         else if (!op->bypassed && op->op == GeometryOpNode::kTwist)
            Add(out, op->amount, 0.0f, 3.0f, "twist");
      }
      else if (auto* field = dynamic_cast<FieldElementNode*>(geo))
      {
         for (Field::ParamEntry& p : field->GetParamTable().Params())
            if (p.isDeclared && p.maxValue > p.minValue)
               Add(out, p.value, p.minValue, p.maxValue, p.name);
      }
      else if (auto* model = dynamic_cast<ModelSourceNode*>(geo))
      {
         for (int i = 0; i < model->MorphCount(); i++)
            Add(out, model->morph[i], 0.0f, 1.0f, model->MorphName(i));
      }
   }
   return out;
}

ShapeTune::ShapeTune(AudioEffectNode& node, const float* targets, int count)
{
   mGeo = node.geometry;
   mCount = std::clamp(count, 1, 3);
   for (int i = 0; i < mCount; i++)
      mTargets[i] = std::max(targets[i], 1.0f);
   if (!mGeo)
   {
      Fail("cable a shape into the shape pin first", false);
      return;
   }
   if (mCount < 2)
   {
      Fail("set a target for mode 2 (mode 1 is just Tune)", false);
      return;
   }
   mVars = Variables(mGeo);
   if (mVars.empty())
   {
      Fail("this shape has no parameter to search: add a Transform and let it scale", false);
      return;
   }
   for (const Var& v : mVars)
      mStart.push_back((*v.value - v.lo) / (v.hi - v.lo));
   mBest = mCurrent = mBase = mStart;
}

ShapeTune::~ShapeTune()
{
   if (mWorker.joinable())
      mWorker.join();
}

void ShapeTune::Apply(const std::vector<float>& x)
{
   for (size_t i = 0; i < mVars.size(); i++)
      *mVars[i].value = mVars[i].lo + x[i] * (mVars[i].hi - mVars[i].lo);
}

void ShapeTune::Fail(const std::string& why, bool restore)
{
   if (restore)
      Apply(mStart);
   mReport = { why };
   mReached = false;
   mState = State::kDone;
}

void ShapeTune::Propose()
{
   const int dims = (int)mVars.size();
   const int spread = std::min(12 * dims, 48);
   if (mFinal)
      return;
   if (mEvals == 0)
      mCurrent = mStart;
   else if (mSample < spread)
   {
      static const int kPrimes[kMaxVars] = { 2, 3, 5, 7, 11, 13 };
      mSample++;
      for (int d = 0; d < dims; d++)
         mCurrent[d] = Halton(mSample, kPrimes[d]);
   }
   else
   {
      // Coordinate step around the best: +step and -step on each variable, halving when a whole round fails.
      for (;;)
      {
         if (mAxis == 0)
         {
            mBase = mBest;
            mImproved = false;
         }
         if (mAxis >= 2 * dims)
         {
            if (!mImproved)
               mStep *= 0.5f;
            mAxis = 0;
            continue;
         }
         const int d = mAxis / 2;
         const float sign = (mAxis % 2) ? -1.0f : 1.0f;
         mAxis++;
         mCurrent = mBest;
         mCurrent[d] = std::clamp(mCurrent[d] + sign * mStep, 0.0f, 1.0f);
         if (mCurrent[d] != mBest[d])
            break;
      }
   }
}

void ShapeTune::Score()
{
   mEvals++;
   double cost = 1e30;
   if (mModes.valid && mModes.count >= mCount)
   {
      cost = 0.0;
      for (int j = 1; j < mCount; j++)
      {
         const double cents = 1200.0 * std::log2(std::sqrt((double)mModes.lambda[j] / mModes.lambda[0]) / (mTargets[j] / mTargets[0]));
         cost += cents * cents;
      }
   }
   if (cost < mBestCost)
   {
      mBestCost = cost;
      mBest = mCurrent;
      mImproved = true;
   }
}

void ShapeTune::Finish(AudioEffectNode& node)
{
   mState = State::kDone;
   if (!mModes.valid || mModes.count < mCount)
   {
      Fail("the shape could not be solved", true);
      return;
   }
   // Mode 1 is exact by Tune; the shape only had to get the ratios.
   const bool sizePitch = node.Param("sizePitch") > 0.5f;
   const double ref = sizePitch ? 9.8696044 : mModes.lambda[0];
   const float wanted = (float)(mTargets[0] / std::sqrt(mModes.lambda[0] / ref));
   const float tune = std::clamp(wanted, 20.0f, 2000.0f);
   if (float* p = node.ParamPtr("tune"))
      *p = tune;
   mReport.clear();
   mReached = true;
   mWorstCents = 0.0f;
   for (int j = 0; j < mCount; j++)
   {
      const float f = (float)(tune * std::sqrt(mModes.lambda[j] / ref));
      const float cents = 1200.0f * std::log2(f / mTargets[j]);
      mWorstCents = std::max(mWorstCents, std::fabs(cents));
      char line[128];
      snprintf(line, sizeof(line), "mode %d: %.1f Hz for %.1f (%+.0f cents)%s", j + 1, f, mTargets[j], cents,
               std::fabs(cents) > kReachedCents ? ", not reached" : "");
      mReport.push_back(line);
      mReached = mReached && std::fabs(cents) <= kReachedCents;
   }
   if (!mReached)
      mReport.push_back("this shape cannot reach these pitches; closest kept");
}

void ShapeTune::Step(AudioEffectNode& node)
{
   if (mState == State::kDone)
      return;
   // The pin or the chain behind it changed: the pointers we hold may be gone.
   bool same = node.geometry == mGeo;
   if (same)
   {
      const std::vector<Var> now = Variables(mGeo);
      same = now.size() == mVars.size();
      for (size_t i = 0; same && i < now.size(); i++)
         same = now[i].value == mVars[i].value;
   }
   if (!same)
   {
      Fail("stopped: the shape's chain changed", false);
      return;
   }

   if (mState == State::kPropose)
   {
      Propose();
      Apply(mFinal ? mBest : mCurrent);
      mWait = 2; // let every node of the chain cook with the new values
      mState = State::kCooking;
      return;
   }
   if (mState == State::kCooking)
   {
      if (--mWait > 0)
         return;
      const std::vector<float>& x = mFinal ? mBest : mCurrent;
      for (size_t i = 0; i < mVars.size(); i++)
         if (std::fabs(*mVars[i].value - (mVars[i].lo + x[i] * (mVars[i].hi - mVars[i].lo))) > 1e-5f)
         {
            const std::string name = mVars[i].name;
            mVars.erase(mVars.begin() + i); // whatever drives it owns it; put the others back
            mStart.erase(mStart.begin() + i);
            Fail("stopped: '" + name + "' is driven by a cable; unplug it to tune", true);
            return;
         }
      const Mesh& mesh = mGeo->GetMesh();
      float scale[3] = { 1.0f, 1.0f, 1.0f };
      if (node.Param("sizePitch") > 0.5f)
      {
         const Mat4 model = mGeo->GetModelMatrix();
         for (int a = 0; a < 3; a++)
         {
            const float* col = model.m + 4 * a;
            scale[a] = std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]);
         }
      }
      std::vector<float> pos;
      pos.reserve(mesh.vertices.size() * 3);
      for (const Vertex& v : mesh.vertices)
         pos.insert(pos.end(), { v.px * scale[0], v.py * scale[1], v.pz * scale[2] });
      std::vector<uint32_t> idx(mesh.indices.begin(), mesh.indices.end());
      const int cap = mFinal ? 3000 : kSearchVertices;
      mSolved.store(false, std::memory_order_relaxed);
      mState = State::kSolving;
      auto solve = [this, p = std::move(pos), i = std::move(idx), cap]() {
         mModes = MeshModalSolver::Solve(p.data(), (int)(p.size() / 3), i.data(), (int)i.size(), 8, cap);
         mSolved.store(true, std::memory_order_release);
      };
#ifdef __EMSCRIPTEN__
      solve();
#else
      mWorker = std::thread(std::move(solve));
#endif
      return;
   }
   if (!mSolved.load(std::memory_order_acquire))
      return;
   if (mWorker.joinable())
      mWorker.join();
   if (mFinal)
   {
      Finish(node);
      return;
   }
   Score();
   if (mBestCost < 4.0 || mStep < 0.002f || mEvals >= kMaxEvals)
      mFinal = true;
   mState = State::kPropose;
}
