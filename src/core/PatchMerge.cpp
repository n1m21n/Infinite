#include "core/PatchMerge.h"

#include <algorithm>
#include <map>
#include <set>
#include <type_traits>
#include <utility>

namespace Patch
{
   namespace
   {
      using Conflicts = std::vector<MergeConflict>;

      // A record as the file would hold it, so nothing here has to know every field and none can be forgotten.
      template <typename Put> std::string Line(const Put& put)
      {
         static const std::string empty = [] { std::string s; WriteText(Data(), s); return s; }();
         Data d;
         put(d);
         std::string s;
         WriteText(d, s);
         size_t from = 0;
         while (from < s.size() && from < empty.size() && s[from] == empty[from])
            from++;
         from = from == 0 ? 0 : s.rfind('\n', from - 1) + 1;
         size_t to = 0;
         while (to < s.size() - from && to < empty.size() && s[s.size() - 1 - to] == empty[empty.size() - 1 - to])
            to++;
         s = s.substr(from, s.size() - from - to);
         while (!s.empty() && s.back() == '\n')
            s.pop_back();
         return s;
      }

      // One side's change wins over no change; two different changes keep mine and are told.
      template <typename T, typename Text>
      const T* Pick(const T* base, const T* mine, const T* theirs, const Text& text, const std::string& where, Conflicts& conflicts)
      {
         const auto say = [&](const T* v) { return v != nullptr ? text(*v) : std::string(); };
         const std::string b = say(base), m = say(mine), t = say(theirs);
         if (m == t || t == b)
            return mine;
         if (m == b)
            return theirs;
         conflicts.push_back({ where, b, m, t });
         return mine;
      }

      template <typename T, typename Key, typename Text>
      std::vector<T> Lists(const std::vector<T>& base, const std::vector<T>& mine, const std::vector<T>& theirs, const std::string& name,
                           const Key& key, const Text& text, Conflicts& conflicts)
      {
         using K = std::decay_t<decltype(key(std::declval<T>()))>;
         std::map<K, const T*> b, m, t;
         for (const T& x : base) b[key(x)] = &x;
         for (const T& x : mine) m[key(x)] = &x;
         for (const T& x : theirs) t[key(x)] = &x;
         const auto in = [](const std::map<K, const T*>& all, const K& k) { const auto it = all.find(k); return it == all.end() ? nullptr : it->second; };
         std::vector<T> out;
         const auto take = [&](const T& x)
         {
            const K k = key(x);
            const T* own = in(m, k);
            if (const T* one = Pick(in(b, k), own, in(t, k), text, name + " " + text(own != nullptr ? *own : x), conflicts))
               out.push_back(*one);
         };
         for (const T& x : mine) take(x);
         for (const T& x : theirs)
            if (!m.count(key(x)))
               take(x);
         return out;
      }

      template <typename T, typename Text>
      T Whole(const T& base, const T& mine, const T& theirs, const std::string& name, const Text& text, Conflicts& conflicts)
      {
         return *Pick(&base, &mine, &theirs, text, name, conflicts);
      }

      // Every place a node's number is written.
      void Renumber(Data& d, const std::map<int, int>& to)
      {
         const auto fix = [&](int& i) { if (const auto it = to.find(i); it != to.end()) i = it->second; };
         for (NodeRecord& n : d.nodes) fix(n.index);
         for (auto* list : { &d.cables, &d.geometry, &d.audio, &d.notes })
            for (CableRecord& c : *list) fix(c.dstIndex), fix(c.srcIndex);
         for (ModRecord& r : d.modulation) fix(r.dstIndex), fix(r.srcIndex);
         for (PaletteRecord& r : d.palette) fix(r.dstIndex), fix(r.srcIndex);
         for (ExprRecord& r : d.expressions) fix(r.dstIndex);
         for (HostParamRecord& r : d.hostParams) fix(r.dstIndex);
         for (GestureRecord& r : d.gestures) fix(r.dstIndex);
         for (PerfRecord& r : d.performance)
         {
            fix(r.dstIndex);
            for (auto* list : { &r.targets, &r.targetsY })
               for (PerfTarget& t : *list) fix(t.dstIndex);
         }
         for (int& n : d.viewport.nodes) fix(n);
      }

      // A file written by hand has no uids, and each app that opens it makes its own. Such nodes are the same node when
      // number and type are, and from here on they have one uid everywhere.
      void SameIds(Data& base, const Data& mine, Data& theirs)
      {
         const auto match = [](auto& d, const NodeRecord& n)
         {
            const auto it = std::find_if(d.nodes.begin(), d.nodes.end(), [&](const NodeRecord& x) { return x.index == n.index && x.typeName == n.typeName; });
            return it == d.nodes.end() ? nullptr : &*it;
         };
         for (NodeRecord& b : base.nodes)
         {
            if (b.uid != 0)
               continue;
            const NodeRecord* m = match(mine, b);
            NodeRecord* t = match(theirs, b);
            b.uid = m != nullptr ? m->uid : t != nullptr ? t->uid : 0;
            if (t == nullptr || t->uid == b.uid)
               continue;
            for (StreamRecord& s : theirs.streams)
            {
               if (t->uid != 0 && s.noteNodeUid == t->uid) s.noteNodeUid = b.uid;
               for (ClipRecord& c : s.clips)
                  if (t->uid != 0 && c.srcUid == t->uid) c.srcUid = b.uid;
            }
            t->uid = b.uid;
         }
      }

      // A binding written without its range gets one the first time its node is drawn. That is no edit of anyone's.
      void SameRanges(Data* sides[3])
      {
         for (Data* d : { sides[0], sides[1], sides[2] })
            for (ModRecord& m : d->modulation)
               for (int i = 0; i < 3 && !m.hasRange; i++)
                  for (const ModRecord& o : sides[i]->modulation)
                     if (o.hasRange && o.dstIndex == m.dstIndex && o.dstParam == m.dstParam && o.srcIndex == m.srcIndex && o.srcOutput == m.srcOutput &&
                         o.polarity == m.polarity && o.depth == m.depth && o.centre == m.centre)
                     {
                        m.hasRange = true, m.lo = o.lo, m.hi = o.hi;
                        break;
                     }
      }

      // Gives what theirs added numbers nobody uses, and gives a node both sides know mine's number.
      Data Aligned(const Data& base, const Data& mine, Data theirs)
      {
         std::map<uint64_t, int> known;
         std::set<uint64_t> shared;
         std::set<int> taken;
         int next = 1;
         for (const Data* d : { &base, &mine, const_cast<const Data*>(&theirs) })
            for (const NodeRecord& n : d->nodes)
               next = std::max(next, n.index + 1);
         for (const NodeRecord& n : base.nodes)
            if (n.uid != 0) shared.insert(n.uid), known[n.uid] = n.index;
         for (const NodeRecord& n : mine.nodes)
         {
            taken.insert(n.index);
            if (shared.count(n.uid)) known[n.uid] = n.index;
         }
         std::set<int> old;
         for (const NodeRecord& n : base.nodes) old.insert(n.index);
         std::map<int, int> to;
         uint64_t uid = 1;
         for (const Data* d : { &base, &mine, const_cast<const Data*>(&theirs) })
            for (const NodeRecord& n : d->nodes)
               uid = std::max(uid, n.uid + 1);
         for (NodeRecord& n : theirs.nodes)
         {
            if (shared.count(n.uid) || (n.uid == 0 && old.count(n.index)))
            {
               if (n.uid != 0 && known[n.uid] != n.index) to[n.index] = known[n.uid];
               continue;
            }
            if (taken.count(n.index) || old.count(n.index)) to[n.index] = next++;
            if (n.uid != 0 && std::any_of(mine.nodes.begin(), mine.nodes.end(), [&](const NodeRecord& m) { return m.uid == n.uid; }))
            {
               for (StreamRecord& s : theirs.streams)
               {
                  if (s.noteNodeUid == n.uid) s.noteNodeUid = uid;
                  for (ClipRecord& c : s.clips)
                     if (c.srcUid == n.uid) c.srcUid = uid;
               }
               n.uid = uid++;
            }
         }
         Renumber(theirs, to);

         // New lanes, clips, markers and groups count up from the same number on both sides.
         std::set<uint64_t> had, used;
         const auto ids = [](const Data& d, std::set<uint64_t>& out)
         {
            for (const StreamRecord& s : d.streams)
            {
               out.insert(s.id);
               for (const ClipRecord& c : s.clips) out.insert(c.id);
            }
            for (const MarkerRecord& m : d.markers) out.insert(m.id);
            for (const TrackGroupRecord& g : d.trackGroups) out.insert(g.id);
         };
         ids(base, had), ids(mine, used);
         uint64_t id = std::max(mine.arrangeSettings.nextId, theirs.arrangeSettings.nextId);
         std::map<uint64_t, uint64_t> moved;
         const auto fresh = [&](uint64_t& x)
         {
            if (x != 0 && !had.count(x) && used.count(x))
               x = moved.emplace(x, id).second ? id++ : moved[x];
         };
         for (StreamRecord& s : theirs.streams)
         {
            fresh(s.id);
            for (ClipRecord& c : s.clips) fresh(c.id);
         }
         for (MarkerRecord& m : theirs.markers) fresh(m.id);
         for (TrackGroupRecord& g : theirs.trackGroups) fresh(g.id);
         for (StreamRecord& s : theirs.streams)
            if (const auto it = moved.find(s.groupId); it != moved.end()) s.groupId = it->second;
         theirs.arrangeSettings.nextId = id;
         return theirs;
      }
   }

   Data Merge(const Data& start, const Data& own, const Data& given, Conflicts& conflicts,
              const std::function<bool(const NodeRecord&, const std::string&)>& driven)
   {
      Data base = start, mine = own, theirs = given;
      SameIds(base, mine, theirs);
      theirs = Aligned(base, mine, std::move(theirs));
      Data* sides[3] = { &base, &mine, &theirs };
      SameRanges(sides);
      Data out = mine;
      const auto name = [](const NodeRecord& n) { return n.id.empty() ? "node " + std::to_string(n.index) : n.id; };

      // ---- nodes: field by field, so two people can turn two knobs of one node ---------------------------------------
      const auto find = [](const Data& d, const NodeRecord& n) -> const NodeRecord*
      {
         for (const NodeRecord& x : d.nodes)
            if (n.uid != 0 && x.uid != 0 ? x.uid == n.uid : x.index == n.index)
               return &x;
         return nullptr;
      };
      const auto block = [](const NodeRecord& n)
      {
         NodeRecord bare = n;
         bare.index = 0, bare.x = bare.y = 0;
         return Line([&](Data& d) { d.nodes.push_back(bare); });
      };
      const auto wired = [](const Data& d, int index)
      {
         std::set<std::string> all;
         for (const auto* list : { &d.cables, &d.geometry, &d.audio, &d.notes })
            for (const CableRecord& c : *list)
               if (c.dstIndex == index || c.srcIndex == index)
                  all.insert(std::to_string(c.dstIndex) + "." + std::to_string(c.dstSlot) + "<" + std::to_string(c.srcIndex) + "." + std::to_string(c.srcOutput));
         return all;
      };
      out.nodes.clear();
      std::set<int> kept;
      const auto keep = [&](const NodeRecord& n) { out.nodes.push_back(n), kept.insert(n.index); };
      for (const NodeRecord& m : mine.nodes)
      {
         const NodeRecord *b = find(base, m), *t = find(theirs, m);
         if (b == nullptr || t == nullptr)
         {
            // Mine is new, or theirs removed it: it goes only if nothing here was worked on.
            if (b == nullptr || block(*b) != block(m) || wired(base, m.index) != wired(mine, m.index))
            {
               if (b != nullptr) conflicts.push_back({ name(m), "", "edited", "removed" });
               keep(m);
            }
            continue;
         }
         NodeRecord n = m;
         const auto one = [&](const char* what, auto NodeRecord::* f)
         {
            const auto text = [](const auto& v) { if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::string>) return "=" + v; else return std::to_string(v); };
            n.*f = Whole((*b).*f, m.*f, (*t).*f, name(m) + " " + what, text, conflicts);
         };
         // Where a node sits is nobody's sound or picture: two moves are not a conflict.
         if (m.x == b->x && m.y == b->y) n.x = t->x, n.y = t->y;
         one("id", &NodeRecord::id), one("bypassed", &NodeRecord::bypassed);
         using Param = std::pair<std::string, std::string>;
         const auto still = [&](std::vector<Param> list)
         {
            if (driven)
               for (Param& p : list)
                  if (const size_t sp = p.first.find(' '); driven(m, sp == std::string::npos ? p.first : p.first.substr(sp + 1)))
                     p.second.clear();
            return list;
         };
         n.params = Lists<Param>(still(b->params), still(m.params), still(t->params), name(m), [](const Param& p) { return p.first; },
                                 [](const Param& p) { return p.first + " " + p.second; }, conflicts);
         for (Param& p : n.params)
            for (const Param& own : m.params)
               if (p.second.empty() && own.first == p.first) p.second = own.second;
         keep(n);
      }
      for (const NodeRecord& t : theirs.nodes)
         if (find(mine, t) == nullptr)
         {
            const NodeRecord* b = find(base, t);
            if (b == nullptr)
               keep(t);
            else if (block(*b) != block(t) || wired(base, t.index) != wired(theirs, t.index))
            {
               conflicts.push_back({ name(t), "", "removed", "edited" });
               keep(t);
            }
         }

      // ---- what ties nodes together ------------------------------------------------------------------------------------
      const auto cables = [&](std::vector<CableRecord> Data::* list, const char* what, bool many)
      {
         out.*list = Lists<CableRecord>(base.*list, mine.*list, theirs.*list, what,
            [&](const CableRecord& c) { return std::vector<int>{ c.dstIndex, c.dstSlot, many ? c.srcIndex : 0, many ? c.srcOutput : 0 }; },
            [&](const CableRecord& c) { return Line([&](Data& d) { (d.*list).push_back(c); }); }, conflicts);
      };
      cables(&Data::cables, "picture cable", false), cables(&Data::geometry, "3D cable", false), cables(&Data::audio, "sound cable", false);
      cables(&Data::notes, "note cable", true);   // several generators may play one synth
      const auto bound = [](const auto& r) { return std::pair<int, int>(r.dstIndex, r.dstParam); };
      const auto lists = [&](auto list, const char* what, const auto& key)
      {
         using T = typename std::decay_t<decltype(out.*list)>::value_type;
         out.*list = Lists<T>(base.*list, mine.*list, theirs.*list, what, key, [&](const T& x) { return Line([&](Data& d) { (d.*list).push_back(x); }); }, conflicts);
      };
      lists(&Data::modulation, "modulation", bound), lists(&Data::expressions, "formula", bound), lists(&Data::gestures, "gesture", bound);
      lists(&Data::palette, "palette", [](const PaletteRecord& r) { return std::pair<int, int>(r.dstIndex, r.dstColor); });
      lists(&Data::hostParams, "host control", [](const HostParamRecord& r) { return r.slot; });
      lists(&Data::globals, "global", [](const GlobalRecord& r) { return r.name; });
      lists(&Data::markers, "marker", [](const MarkerRecord& r) { return r.id; });
      lists(&Data::trackGroups, "track group", [](const TrackGroupRecord& r) { return r.id; });

      // ---- the timeline: each clip is one thing, and a lane without its clips is one ------------------------------------
      {
         std::vector<StreamRecord> bare[3];
         std::map<uint64_t, std::vector<ClipRecord>> clips[3];
         const Data* sides[3] = { &base, &mine, &theirs };
         for (int i = 0; i < 3; i++)
            for (const StreamRecord& s : sides[i]->streams)
            {
               clips[i][s.id] = s.clips;
               bare[i].push_back(s), bare[i].back().clips.clear();
            }
         out.streams = Lists<StreamRecord>(bare[0], bare[1], bare[2], "track", [](const StreamRecord& s) { return s.id; },
                                           [](const StreamRecord& s) { return Line([&](Data& d) { d.streams.push_back(s); }); }, conflicts);
         for (StreamRecord& s : out.streams)
            s.clips = Lists<ClipRecord>(clips[0][s.id], clips[1][s.id], clips[2][s.id], "clip", [](const ClipRecord& c) { return c.id; },
               [&](const ClipRecord& c) { return Line([&](Data& d) { StreamRecord lane; lane.id = 1, lane.type = s.type; lane.clips.push_back(c); d.streams.push_back(lane); }); }, conflicts);
         // Two clips put on the same stretch of one lane by two people: both stay in the lists, so it has to be told.
         for (const StreamRecord& s : out.streams)
            for (size_t i = 0; i < s.clips.size(); i++)
               for (size_t j = i + 1; j < s.clips.size(); j++)
                  if (const ClipRecord &a = s.clips[i], &b = s.clips[j]; a.sessionScene < 0 && b.sessionScene < 0 &&
                      a.startTick < b.startTick + b.lengthTick && b.startTick < a.startTick + a.lengthTick)
                     conflicts.push_back({ "track " + std::to_string(s.id), "", "clip " + std::to_string(a.id), "clip " + std::to_string(b.id) + " covers it" });
      }

      // ---- one of each -------------------------------------------------------------------------------------------------
      const auto number = [](const auto& v) { return std::to_string(v); };
      out.transport.bpm = Whole(base.transport.bpm, mine.transport.bpm, theirs.transport.bpm, "tempo", number, conflicts);
      out.transport.key = Whole(base.transport.key, mine.transport.key, theirs.transport.key, "key", number, conflicts);
      out.transport.scale = Whole(base.transport.scale, mine.transport.scale, theirs.transport.scale, "scale", number, conflicts);
      const auto meter = [](const TransportRecord& t) { return std::to_string(t.timeSigNum) + "/" + std::to_string(t.timeSigDen); };
      const TransportRecord time = Whole(base.transport, mine.transport, theirs.transport, "time signature", meter, conflicts);
      out.transport.timeSigNum = time.timeSigNum, out.transport.timeSigDen = time.timeSigDen;
      const auto whole = [&](auto part, const char* what)
      { out.*part = Whole(base.*part, mine.*part, theirs.*part, what, [&](const auto& v) { return Line([&](Data& d) { d.*part = v; }); }, conflicts); };
      whole(&Data::performance, "performance pads"), whole(&Data::perfLayout, "performance pages"), whole(&Data::scenes, "scenes");
      whole(&Data::sessionQuantize, "session quantize"), whole(&Data::studio, "sample studio"), whole(&Data::fieldPages, "field pages"), whole(&Data::checks, "checks");
      out.arrangeSettings.nextId = std::max(mine.arrangeSettings.nextId, theirs.arrangeSettings.nextId);

      // ---- nothing may point at a node that is gone ----------------------------------------------------------------------
      const auto gone = [&](int i) { return i >= 0 && !kept.count(i); };
      const auto prune = [&](auto& list, const auto& lost) { list.erase(std::remove_if(list.begin(), list.end(), lost), list.end()); };
      for (auto* list : { &out.cables, &out.geometry, &out.audio, &out.notes })
         prune(*list, [&](const CableRecord& c) { return gone(c.dstIndex) || gone(c.srcIndex); });
      prune(out.modulation, [&](const ModRecord& r) { return gone(r.dstIndex) || gone(r.srcIndex); });
      prune(out.palette, [&](const PaletteRecord& r) { return gone(r.dstIndex) || gone(r.srcIndex); });
      prune(out.expressions, [&](const ExprRecord& r) { return gone(r.dstIndex); });
      prune(out.gestures, [&](const GestureRecord& r) { return gone(r.dstIndex); });
      prune(out.hostParams, [&](const HostParamRecord& r) { return gone(r.dstIndex); });
      prune(out.viewport.nodes, gone);
      return out;
   }
}
