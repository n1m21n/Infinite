#pragma once

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "INode.h"

// The shared sim cache (PLAN_SIM_10X, D0.1): key states of a running
// simulation, kept in RAM a quarter second apart, so putting the playhead back
// resumes from the nearest key instead of starting the sheet over, and a sim
// that already ran never has to run again to show a frame it has passed.
//
// A key holds the state at full precision (positions, velocities, the clocks),
// so restoring one and stepping on reproduces the run from that key exactly.
// The keys stay valid while nothing that shapes the run changes: the node
// clears the cache when its input, its collider or any of its parameters
// change (SimParamHash below), and also whenever its own Reset() runs.
//
// Memory: each node's cache has a budget. When the keys outgrow it, every
// other key is dropped and the spacing doubles, so a long shot keeps keys over
// all of its length rather than only its start.
template <class State>
class SimKeyCache
{
public:
   struct Key
   {
      double seconds = 0.0;   // transport time at the end of the cook the key was taken in
      State state;
      size_t bytes = 0;
   };

   double spacing = 0.25;
   size_t budget = 256u * 1024u * 1024u;

   void Clear()
   {
      mKeys.clear();
      mBytes = 0;
      spacing = 0.25;
   }
   bool Empty() const { return mKeys.empty(); }
   size_t Count() const { return mKeys.size(); }
   size_t Bytes() const { return mBytes; }

   // True when no key sits within the spacing of `seconds`.
   bool Wants(double seconds) const
   {
      const auto it = std::lower_bound(mKeys.begin(), mKeys.end(), seconds,
                                       [](const Key& k, double s) { return k.seconds < s; });
      if (it != mKeys.end() && it->seconds - seconds < spacing * 0.999)
         return false;
      if (it != mKeys.begin() && seconds - std::prev(it)->seconds < spacing * 0.999)
         return false;
      return true;
   }

   void Add(double seconds, State&& state, size_t bytes)
   {
      if (bytes > budget)
         return;
      Key k;
      k.seconds = seconds;
      k.state = std::move(state);
      k.bytes = bytes;
      const auto it = std::upper_bound(mKeys.begin(), mKeys.end(), seconds,
                                       [](double s, const Key& key) { return s < key.seconds; });
      mKeys.insert(it, std::move(k));
      mBytes += bytes;
      while (mBytes > budget && mKeys.size() > 1)
         Thin();
   }

   // The latest key at or before `seconds`, or null.
   const Key* AtOrBefore(double seconds) const
   {
      const auto it = std::upper_bound(mKeys.begin(), mKeys.end(), seconds + 1e-9,
                                       [](double s, const Key& key) { return s < key.seconds; });
      if (it == mKeys.begin())
         return nullptr;
      return &*std::prev(it);
   }

private:
   void Thin()
   {
      std::vector<Key> kept;
      kept.reserve(mKeys.size() / 2 + 1);
      mBytes = 0;
      for (size_t i = 0; i < mKeys.size(); i += 2)
      {
         mBytes += mKeys[i].bytes;
         kept.push_back(std::move(mKeys[i]));
      }
      mKeys.swap(kept);
      spacing *= 2.0;
   }

   std::vector<Key> mKeys;
   size_t mBytes = 0;
};

// A fingerprint of every parameter a node saves, so a cache can tell that a
// knob moved and its keys no longer describe this run.
struct SimParamHash : public ParamVisitor
{
   unsigned long long h = 1469598103934665603ULL;
   void Mix(const void* p, size_t n)
   {
      const unsigned char* b = (const unsigned char*)p;
      for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
   }
   void Float(const char*, float& v) override { Mix(&v, sizeof v); }
   void Int(const char*, int& v) override { Mix(&v, sizeof v); }
   void Bool(const char*, bool& v) override { const unsigned char c = v ? 1 : 0; Mix(&c, 1); }
   void Text(const char*, std::string& v) override { Mix(v.data(), v.size()); }
   void Color(const char*, float rgb[3]) override { Mix(rgb, sizeof(float) * 3); }

   static unsigned long long Of(INode& node)
   {
      SimParamHash p;
      node.VisitParams(p);
      return p.h;
   }
};
