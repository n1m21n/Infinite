// INFINITE_PERSISTTEST: every registered node type survives save/load and undo/redo with every control,
// cable and canvas state intact. Values are set the way the product sets them (an expression on each control the
// node's own body registered, plus a mutation through VisitParams), so a control that is drawn but never saved
// shows up as a mismatch.
//
// INFINITE_PERSISTTEST=1 runs every type; =<text> runs only types whose name contains <text>.
// Prints one line per mismatch, then "PERSISTTEST OK" or "PERSISTTEST FAIL".
#include "app/AppShared.h"
#include "core/Modulation.h"
#include "platform/AppPaths.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <set>

namespace app
{
namespace
{
   constexpr int kBatch = 6;

   struct PersistMutate : public ParamVisitor
   {
      int index = 0;
      bool formula = false;
      void Float(const char*, float& v) override { v += 1.0f + (float)(index++ % 5) * 0.1f; }
      void Int(const char* name, int& v) override
      {
         if (strcmp(name, "mode") != 0 || !formula) // Formula's mode 1 is read as the Shadertoy node
            v += 1;
         index++;
      }
      void Bool(const char* name, bool& v) override
      {
         // A Field Modulator forces valueMode on, so a saved "off" is not a state a user can reach.
         if (strcmp(name, "valueMode") != 0)
            v = !v;
         index++;
      }
      void Text(const char*, std::string&) override { index++; } // paths and code: a junk value only breaks the load
      void Color(const char*, float rgb[3]) override
      {
         for (int i = 0; i < 3; i++)
            rgb[i] = rgb[i] > 0.5f ? rgb[i] - 0.21f - 0.02f * i : rgb[i] + 0.23f + 0.02f * i;
         index++;
      }
   };

   // Everything about the live graph that a user would call "the same patch". Keyed by position in gNodes, not by
   // node index, because a load renumbers.
   struct Snapshot
   {
      std::map<std::string, std::string> items;
   };

   int OrdinalOf(const void* source)
   {
      int i = 0;
      for (GraphNode& gn : gNodes)
      {
         INode* n = gn.node.get();
         if (source == (const void*)n)
            return i;
         if (auto* geo = dynamic_cast<IGeometrySource*>(n); geo && source == (const void*)geo)
            return i;
         if (auto* pal = dynamic_cast<IPaletteSource*>(n); pal && source == (const void*)pal)
            return i;
         for (int o = 0; o < std::max(1, n->OutputCount()); o++)
            if (IModulator* mod = ModulatorForOutput(n, o); mod && source == (const void*)mod)
               return i;
         i++;
      }
      return -1;
   }

   void SnapshotWires(Snapshot& s)
   {
      auto add = [&](int dst, const char* kind, int slot, int src, int output)
      {
         s.items["wire n" + std::to_string(dst) + " " + kind + std::to_string(slot)] =
            "n" + std::to_string(src) + ":" + std::to_string(output);
      };
      int i = 0;
      for (GraphNode& gn : gNodes)
      {
         for (int slot = 0; slot < InputCountFor(gn); slot++)
            if (ImageCable* c = CableFor(gn, slot); c && c->IsConnected())
               add(i, "img", slot, OrdinalOf(c->GetSource()), c->GetSourceOutput());
         for (int slot = 0; slot < kMaxAudioSlots; slot++)
            if (AudioCable* c = gn.node->AudioInputSlot(slot); c && c->IsConnected())
               add(i, "aud", slot, OrdinalOf(c->GetSource()), c->GetOutputSlot());
         for (int slot = 0; slot < kMaxNoteSlots; slot++)
            if (NoteCable* c = gn.node->NoteInputSlot(slot); c && c->IsConnected())
               add(i, "note", slot, OrdinalOf(c->GetSource()), c->GetOutputSlot());
         for (int slot = 0; slot < kMaxGeometrySlots; slot++)
            if (IGeometrySource** f = gn.node->GeometryInputSlot(slot); f && *f)
               add(i, "geo", slot, OrdinalOf(*f), 0);
         for (int slot = 0; slot < gn.node->ModulatorInputCount(); slot++)
            if (IModulator** f = gn.node->ModulatorInputSlot(slot); f && *f)
               add(i, "modin", slot, OrdinalOf(*f), 0);
         if (auto* r = dynamic_cast<Render3DNode*>(gn.node.get()))
         {
            if (r->camera)
               add(i, "camera", 0, OrdinalOf(r->camera), 0);
            for (int l = 0; l < Render3DNode::kLightSlots; l++)
               if (r->lights[l])
                  add(i, "light", l, OrdinalOf(r->lights[l]), 0);
         }
         if (auto* sc = dynamic_cast<SetColorNode*>(gn.node.get()); sc && sc->paletteInput)
            add(i, "palettein", 0, OrdinalOf(sc->paletteInput), 0);
         i++;
      }
   }

   Snapshot TakeSnapshot()
   {
      Snapshot s;
      SnapshotWires(s);
      std::map<int, int> ordinal;
      int i = 0;
      for (GraphNode& gn : gNodes)
      {
         ordinal[gn.index] = i;
         const std::string p = "n" + std::to_string(i) + " " + gn.typeName;
         std::vector<std::pair<std::string, std::string>> params;
         Patch::SaveParams(gn.node.get(), params);
         for (const auto& kv : params)
            s.items[p + " key '" + kv.first + "'"] = kv.second;
         s.items[p + " flags"] = std::to_string(gn.showParams) + std::to_string(gn.node->bypassed) +
                                 std::to_string(gn.showMiniViewport) + std::to_string(gn.showAdvancedParams);
         s.items[p + " pos"] = std::to_string((int)std::lround(gn.liveX)) + "," + std::to_string((int)std::lround(gn.liveY));
         i++;
      }
      auto at = [&](int index) { auto it = ordinal.find(index); return it == ordinal.end() ? std::string("?") : std::to_string(it->second); };
      for (const auto& l : Modulation::Instance().Links())
         s.items["mod n" + at(l.first.first) + " p" + std::to_string(l.first.second)] =
            "n" + at(l.second.nodeIndex) + " lo=" + std::to_string(l.second.lo) + " hi=" + std::to_string(l.second.hi) +
            " curve=" + std::to_string(l.second.curve) + " smooth=" + std::to_string(l.second.smoothMs) +
            " on=" + std::to_string(l.second.enabled);
      for (const auto& e : Modulation::Instance().Expressions())
         s.items["expr n" + at(e.first.first) + " p" + std::to_string(e.first.second)] = e.second;
      for (const auto& l : PaletteBinding::Instance().Links())
         s.items["pal n" + at(l.first.first) + " c" + std::to_string(l.first.second)] =
            "n" + at(l.second.nodeIndex) + ":" + std::to_string(l.second.swatchIndex);
      for (GraphNode& gn : gNodes)
         if (auto* g = dynamic_cast<GroupNode*>(gn.node.get()))
         {
            std::set<int> members;
            if (auto it = gGroupMembers.find(g); it != gGroupMembers.end())
               for (int m : it->second)
                  members.insert(atoi(at(m).c_str()));
            std::string list;
            for (int m : members)
               list += std::to_string(m) + " ";
            s.items["group n" + at(gn.index)] = list;
         }
      // What every registered control shows, by label. Catches state a body draws from that VisitParams misses.
      std::map<std::string, int> seen;
      for (const ParamRef& r : Modulation::Instance().FrameParams())
      {
         auto it = ordinal.find(r.nodeIndex);
         if (it == ordinal.end())
            continue;
         std::string key = "n" + std::to_string(it->second) + " control '" + r.name + "'";
         const int n = seen[key]++;
         if (n)
            key += " #" + std::to_string(n);
         char value[32];
         snprintf(value, sizeof(value), "%.4g", r.shownValue);
         s.items[key] = value;
      }
      return s;
   }

   // Values the node itself keeps changing while the patch is open, so two snapshots can differ without a loss.
   bool Runtime(const std::string& type, const std::string& key)
   {
      auto has = [&](const char* k) { return key.find(k) != std::string::npos; };
      return (type == "Moves" && has("key 'f gesture'")) || // wanders on its own
             (type == "Predictive Coloring" && (has("key 's profile'") || has("key 's localProfile'"))); // keeps learning
   }

   // Number of differences; prints the first few per node type.
   int Compare(const char* what, const Snapshot& a, const Snapshot& b, const std::vector<std::string>& types)
   {
      auto same = [](const std::string& x, const std::string& y)
      {
         if (x == y)
            return true;
         char *ex = nullptr, *ey = nullptr;
         const double dx = strtod(x.c_str(), &ex), dy = strtod(y.c_str(), &ey);
         return ex != x.c_str() && ey != y.c_str() && *ex == 0 && *ey == 0 &&
                std::fabs(dx - dy) <= 1e-3 * std::max(1.0, std::fabs(dx));
      };
      std::set<std::string> keys;
      for (const auto& kv : a.items)
         keys.insert(kv.first);
      for (const auto& kv : b.items)
         keys.insert(kv.first);
      int diffs = 0;
      std::map<std::string, int> perNode;
      for (const std::string& k : keys)
      {
         auto ia = a.items.find(k), ib = b.items.find(k);
         if (ia != a.items.end() && ib != b.items.end() && same(ia->second, ib->second))
            continue;
         std::string node = k.substr(0, k.find(' '));
         if (node == "wire")
            node = k.substr(5, k.find(' ', 5) - 5);
         const int ord = atoi(node.c_str() + 1);
         if (ord >= 0 && ord < (int)types.size() && Runtime(types[ord], k))
            continue;
         diffs++;
         if (perNode[node]++ >= 4)
            continue;
         printf("PERSIST %s [%s] %s: '%.60s' -> '%.60s'\n", what,
                ord >= 0 && ord < (int)types.size() ? types[ord].c_str() : "?", k.c_str(),
                ia == a.items.end() ? "(absent)" : ia->second.c_str(),
                ib == b.items.end() ? "(absent)" : ib->second.c_str());
      }
      return diffs;
   }

   struct TypeRef
   {
      std::string category, name;
   };

   // Wire every input of every node in the batch from whichever source type the connection rules accept.
   void WireBatch(const std::vector<int>& dsts, const std::vector<int>& sources)
   {
      for (int dst : dsts)
      {
         GraphNode* gn = FindNodeByIndex(dst);
         if (gn == nullptr)
            continue;
         for (int slot = 0; slot < 24; slot++)
            for (int src : sources)
            {
               GraphNode* s = FindNodeByIndex(src);
               if (s == nullptr || src == dst)
                  continue;
               bool done = false;
               for (int o = 0; o < std::max(1, s->node->OutputCount()) && !done; o++)
               {
                  std::string err;
                  done = ConnectNodes(src, o, dst, slot, err);
               }
               if (done)
                  break;
            }
      }
   }
}

void FrameTest_PERSISTTEST(int frameId, GLFWwindow* window)
{
   const char* env = getenv("INFINITE_PERSISTTEST");
   if (env == nullptr || frameId < 4)
      return;

   static std::vector<TypeRef> types;
   static size_t next = 0;
   static int step = 0, wait = 0;
   static std::vector<int> batch;
   static std::vector<std::string> ordinalTypes;
   static Snapshot before, edited;
   static int failures = 0, tested = 0;
   static size_t nodesBeforeEdit = 0;

   if (types.empty() && next == 0)
   {
      const std::string filter = strcmp(env, "1") == 0 ? "" : env;
      for (const std::string& category : NodeFactory::Instance().GetCategories())
         for (const std::string& name : NodeFactory::Instance().GetNodesInCategory(category))
            if (filter.empty() || name.find(filter) != std::string::npos)
               types.push_back({ category, name });
      printf("PERSISTTEST %zu node types\n", types.size());
      next = 0;
   }
   if (wait > 0)
   {
      wait--;
      return;
   }

   switch (step)
   {
      case 0: // spawn a batch, wire it, move values off their defaults
      {
         if (next >= types.size())
         {
            // Every text value in a patch goes through one escape; the awkward characters have to survive it.
            const std::string awkward = " two  spaces\n\"quotes\" back\\slash\ttab C:\\dir\\n %20 \xc3\xa9 \xe6\x97\xa5 ";
            NewPatch();
            struct SetText : public ParamVisitor
            {
               std::string value, found;
               bool write = false;
               void Float(const char*, float&) override {}
               void Int(const char*, int&) override {}
               void Bool(const char*, bool&) override {}
               void Color(const char*, float[3]) override {}
               void Text(const char* name, std::string& v) override
               {
                  if (strcmp(name, "text") != 0)
                     return;
                  if (write)
                     v = value;
                  found = v;
               }
            } set, get;
            set.value = awkward;
            set.write = true;
            const std::string path = TmpPath("infinite_persisttext.inf");
            if (GraphNode* gn = SpawnNode("Comment", "Compositing", 0.0f, 0.0f))
               gn->node->VisitParams(set);
            if (SavePatchTo(path) && LoadPatchFrom(path))
               for (GraphNode& gn : gNodes)
                  gn.node->VisitParams(get);
            if (set.found != awkward || get.found != awkward)
            {
               printf("PERSIST text did not survive the file: '%s'\n", get.found.c_str());
               failures++;
            }
            printf("PERSISTTEST %d types, %d differences\n", tested, failures);
            printf("%s\n", failures == 0 && tested > 0 ? "PERSISTTEST OK" : "PERSISTTEST FAIL");
            fflush(stdout);
            glfwSetWindowShouldClose(window, 1);
            step = 100;
            return;
         }
         NewPatch();
         batch.clear();
         std::vector<int> dsts, sources;
         const size_t end = std::min(types.size(), next + kBatch);
         for (int i = 0; next < end; next++, i++)
         {
            printf("PERSIST spawn %s\n", types[next].name.c_str());
            fflush(stdout);
            if (GraphNode* gn = SpawnNode(types[next].name, types[next].category, 620.0f * (i % 3), 900.0f * (i / 3)))
            {
               dsts.push_back(gn->index);
               tested++;
            }
         }
         const std::pair<const char*, const char*> feeds[] = {
            { "Shape", "Source" },     { "Cube", "3D" },          { "Camera", "3D" },
            { "Light", "3D" },          { "Oscillator", "Synths" },     { "Note Sequencer", "Notes" },
            { "Constant", "Modulators" }, { "Palette", "Modulators" },
         };
         int f = 0;
         for (const auto& feed : feeds)
            if (GraphNode* gn = SpawnNode(feed.first, feed.second, -700.0f, 320.0f * f++))
               sources.push_back(gn->index);
         WireBatch(dsts, sources);
         batch = dsts;
         for (GraphNode& gn : gNodes)
         {
            gn.showParams = true;
            gn.showAdvancedParams = true;
         }
         for (int idx : batch)
            if (GraphNode* gn = FindNodeByIndex(idx))
            {
               PersistMutate mutate;
               mutate.formula = gn->typeName == "Formula";
               gn->node->VisitParams(mutate);
               ReloadDerivedState(gn->node.get());
            }
         RebuildAudioTopology();
         gRequestFitView = true;
         step = 1;
         wait = 6;
         break;
      }
      case 1: // drive every registered control to a non-default value
      {
         const std::set<int> mine(batch.begin(), batch.end());
         int k = 0;
         for (const ParamRef& r : Modulation::Instance().FrameParams())
         {
            // "preset" is a picker that writes the real parameters; it is not itself saved.
            if (!mine.count(r.nodeIndex) || r.momentary || r.name == "preset")
               continue;
            // Field Modulator's "value" box cannot stay off: saving turns it back on (FieldModulatorNode::VisitParams).
            if (r.name == "value")
               if (GraphNode* gn = FindNodeByIndex(r.nodeIndex); gn && gn->typeName == "Field Modulator")
                  continue;
            float v = r.minValue + (r.maxValue - r.minValue) * (0.37f + 0.19f * (float)(k++ % 3));
            if (r.isBool)
               v = r.shownValue > 0.5f ? 0.0f : 1.0f;
            else if (r.isEnum || r.step >= 1.0f)
               v = std::floor(v + 0.5f);
            char text[32];
            snprintf(text, sizeof(text), "%.5f", v);
            Modulation::Instance().SetExpression(r.nodeIndex, r.paramIndex, text);
         }
         step = 2;
         wait = 4;
         break;
      }
      case 2: // keep the values, drop the expressions
      {
         std::vector<std::pair<int, int>> keys;
         for (const auto& e : Modulation::Instance().Expressions())
            keys.push_back(e.first);
         for (const auto& key : keys)
            Modulation::Instance().ClearExpression(key.first, key.second);
         step = 3;
         wait = 6;
         break;
      }
      case 3: // save, load
      {
         before = TakeSnapshot();
         ordinalTypes.clear();
         for (GraphNode& gn : gNodes)
            ordinalTypes.push_back(gn.typeName);
         const std::string path = TmpPath("infinite_persisttest.inf");
         if (!SavePatchTo(path) || !LoadPatchFrom(path))
         {
            printf("PERSIST save/load refused\n");
            failures++;
         }
         gRequestFitView = true;
         step = 4;
         wait = 6;
         break;
      }
      case 4:
      {
         failures += Compare("load", before, TakeSnapshot(), ordinalTypes);
         // An edit on top of the loaded graph: delete the last node of the batch, then undo it.
         edited = TakeSnapshot();
         nodesBeforeEdit = gNodes.size();
         const int victim = gNodes.empty() ? -1 : gNodes[std::min(gNodes.size(), batch.size()) - 1].index;
         if (victim >= 0)
            RemoveNodeByIndex(victim);
         Undo();
         gRequestFitView = true;
         step = 5;
         wait = 6;
         break;
      }
      case 5:
      {
         failures += Compare("delete+undo", edited, TakeSnapshot(), ordinalTypes);
         Redo();
         if (gNodes.size() + 1 != nodesBeforeEdit)
         {
            printf("PERSIST redo of delete: %zu nodes, expected %zu\n", gNodes.size(), nodesBeforeEdit - 1);
            failures++;
         }
         Undo();
         gRequestFitView = true;
         step = 6;
         wait = 6;
         break;
      }
      case 6:
      {
         failures += Compare("redo+undo", edited, TakeSnapshot(), ordinalTypes);
         step = 0;
         break;
      }
      default:
         break;
   }
}
}

namespace app
{
namespace
{
   // One patch file against what the app holds after opening it. `out` gets one line per loss.
   // `values` runs straight after the load, before modulation writes over the saved numbers; the counts run once
   // the nodes have drawn, which is when bindings named by control attach.
   // A load may rewrite text in two harmless ways: a path written relative to the patch becomes a full one, and a
   // Field node's name:slot map comes back in another order.
   // Prints the losses that are not on the known list and returns how many there were. Each line of the list is
   // a piece of a loss line; '#' starts the reason it is accepted.
   int Report(const std::vector<std::string>& lines)
   {
      static std::vector<std::string> known = []
      {
         std::vector<std::string> list;
         std::ifstream in("tests/headless/patchfile-known.txt");
         for (std::string line; std::getline(in, line);)
         {
            line = line.substr(0, line.find('#'));
            while (!line.empty() && line.back() == ' ')
               line.pop_back();
            if (!line.empty())
               list.push_back(line);
         }
         return list;
      }();
      int count = 0;
      for (const std::string& line : lines)
      {
         bool accepted = false;
         for (const std::string& k : known)
            accepted = accepted || line.find(k) != std::string::npos;
         if (accepted)
            continue;
         if (count++ < 8)
            printf("PATCHFILE %s\n", line.c_str());
      }
      return count;
   }

   bool SameText(const std::string& path, const std::string& key, const std::string& file, const std::string& live)
   {
      if (file == live)
         return true;
      const size_t slash = path.find_last_of('/');
      if (slash != std::string::npos && live == path.substr(0, slash + 1) + file)
         return true;
      // A bundled file (drum kit, sample) named inside another install's Resources folder is found in this one.
      const size_t a = file.find("/Resources/"), b = live.find("/Resources/");
      if (a != std::string::npos && b != std::string::npos && file.compare(a, std::string::npos, live, b, std::string::npos) == 0)
         return true;
      if (key != "s field_paramMap")
         return false;
      auto entries = [](const std::string& text)
      {
         std::set<std::string> set;
         std::stringstream in(text);
         for (std::string item; std::getline(in, item, ',');)
            set.insert(item);
         return set;
      };
      return entries(file) == entries(live);
   }

   void CheckLoadedAgainstFile(const std::string& path, const Patch::Data& file, bool values, std::vector<std::string>& out)
   {
      // A fixture in tests/headless/migration says what an old patch has to open as:
      // "# expect <node> <key type> <key> <value>" and "# expect-type <node> <type>".
      std::map<std::pair<int, std::string>, std::string> expected;
      std::map<int, std::string> expectedType;
      std::ifstream comments(AppPaths::FsPath(path));
      for (std::string line; std::getline(comments, line);)
      {
         std::stringstream in(line);
         std::string hash, word, letter, key, value;
         int node = 0;
         if (!(in >> hash >> word >> node) || hash != "#")
            continue;
         if (word == "expect-type" && std::getline(in >> std::ws, value))
            expectedType[node] = value;
         else if (word == "expect" && in >> letter >> key >> value)
            expected[{ node, letter + " " + key }] = value;
      }
      auto say = [&](const std::string& what) { out.push_back(path + ": " + what); };
      const Patch::Data live = BuildPatchData();
      if (live.nodes.size() < file.nodes.size())
      {
         say("nodes " + std::to_string(file.nodes.size()) + " in the file, " + std::to_string(live.nodes.size()) + " open");
         return;
      }
      for (size_t i = 0; values && i < file.nodes.size(); i++)
      {
         const Patch::NodeRecord& a = file.nodes[i];
         const Patch::NodeRecord& b = live.nodes[i];
         const auto wanted = expectedType.find(a.index);
         const std::string& type = wanted == expectedType.end() ? a.typeName : wanted->second;
         const bool wasShadertoy = a.typeName == "Formula" && b.typeName == "Shadertoy";
         if (type != b.typeName && !wasShadertoy)
         {
            say("node " + std::to_string(i) + " is " + a.typeName + " in the file, " + b.typeName + " open");
            return;
         }
         std::map<std::string, std::string> have(b.params.begin(), b.params.end());
         for (const auto& kv : a.params)
         {
            if (expected.count({ a.index, kv.first }))
               continue; // a migration: checked against what it should become, below
            // Resynthesize lost a mode menu that did nothing (commit 61ee61a10); older patches still name it.
            if (a.typeName == "Resynthesize" && kv.first == "i mode")
               continue;
            auto it = have.find(kv.first);
            if (it == have.end())
            {
               say(a.typeName + " key '" + kv.first + "' is not read (value '" + kv.second.substr(0, 40) + "')");
               continue;
            }
            char *ex = nullptr, *ey = nullptr;
            const double x = strtod(kv.second.c_str(), &ex), y = strtod(it->second.c_str(), &ey);
            if (kv.first.compare(0, 2, "s ") == 0)
            {
               if (!SameText(path, kv.first, Patch::UnescapeText(kv.second), Patch::UnescapeText(it->second)))
               {
                  const std::string x1 = Patch::UnescapeText(kv.second), x2 = Patch::UnescapeText(it->second);
                  size_t at = 0;
                  while (at < x1.size() && at < x2.size() && x1[at] == x2[at])
                     at++;
                  const size_t from = at > 20 ? at - 20 : 0;
                  say(a.typeName + " text '" + kv.first + "' changed at byte " + std::to_string(at) + " (" +
                      std::to_string(x1.size()) + " -> " + std::to_string(x2.size()) + "): '" + x1.substr(from, 60) +
                      "' -> '" + (from < x2.size() ? x2.substr(from, 60) : std::string()) + "'");
               }
            }
            else if (kv.first.compare(0, 2, "c ") == 0)
               continue; // colours are three numbers, written back with full precision
            else if (ex != kv.second.c_str() && *ex == 0 && std::fabs(x - y) > 1e-3 * std::max(1.0, std::fabs(x)))
               say(a.typeName + " '" + kv.first + "' changed: " + kv.second + " -> " + it->second);
         }
         for (const auto& want : expected)
            if (want.first.first == a.index && have[want.first.second] != want.second)
               say(a.typeName + " '" + want.first.second + "' opened as '" + have[want.first.second] + "', expected '" +
                   want.second + "'");
      }
      if (values)
         return;
      auto count = [&](const char* what, size_t want, size_t got)
      {
         if (got < want)
            say(std::string(what) + " " + std::to_string(want) + " in the file, " + std::to_string(got) + " open");
      };
      count("image cables", file.cables.size(), live.cables.size());
      count("geometry/modulator cables", file.geometry.size(), live.geometry.size());
      count("audio cables", file.audio.size(), live.audio.size());
      count("note cables", file.notes.size(), live.notes.size());
      count("modulation links", file.modulation.size(), live.modulation.size());
      count("palette links", file.palette.size(), live.palette.size());
      count("expressions", file.expressions.size(), live.expressions.size());
      count("globals", file.globals.size(), live.globals.size());
      count("performance controls", file.performance.size(), live.performance.size());
      count("gestures", file.gestures.size(), live.gestures.size());
      count("timeline lanes", file.streams.size(), live.streams.size());
      count("markers", file.markers.size(), live.markers.size());
      count("scenes", file.scenes.size(), live.scenes.size());
   }
}

// INFINITE_PATCHFILETEST=<dir>[:<dir>...] opens every .inf under each dir and fails on anything the file holds that the
// open patch does not. Prints "PATCHFILETEST OK" or "PATCHFILETEST FAIL".
void FrameTest_PATCHFILETEST(int frameId, GLFWwindow* window)
{
   const char* env = getenv("INFINITE_PATCHFILETEST");
   if (env == nullptr || frameId < 4)
      return;
   static std::vector<std::string> files;
   static size_t next = 0;
   static int wait = 0, losses = 0, opened = 0, refused = 0;
   static bool listed = false, loaded = false;
   static Patch::Data file;

   if (!listed)
   {
      listed = true;
      std::stringstream dirs(env);
      for (std::string dir; std::getline(dirs, dir, ':');)
      {
         std::error_code ec;
         for (std::filesystem::recursive_directory_iterator it(AppPaths::FsPath(dir), ec), end; it != end; it.increment(ec))
            if (it->path().extension() == ".inf")
               files.push_back(it->path().generic_string());
      }
      std::sort(files.begin(), files.end());
      printf("PATCHFILETEST %zu files\n", files.size());
   }
   if (wait > 0)
   {
      wait--;
      return;
   }
   if (loaded && gPendingKeyed.active)
      return; // bindings written by control name attach once their nodes have drawn
   if (loaded)
   {
      std::vector<std::string> out;
      CheckLoadedAgainstFile(files[next], file, false, out);
      if (!out.empty())
         printf("PATCHFILE note %s: %s\n", files[next].c_str(), gPatchStatus.c_str());
      losses += Report(out);
      loaded = false;
      next++;
   }
   if (next >= files.size())
   {
      printf("PATCHFILETEST %d opened, %d refused, %d losses\n", opened, refused, losses);
      printf("%s\n", losses == 0 && opened > 0 ? "PATCHFILETEST OK" : "PATCHFILETEST FAIL");
      fflush(stdout);
      glfwSetWindowShouldClose(window, 1);
      wait = 1 << 30;
      return;
   }
   std::string error;
   file = Patch::Data();
   printf("PATCHFILE open %s\n", files[next].c_str());
   fflush(stdout);
   if (!Patch::Read(files[next], file, error) || !OpenTemplate(files[next]))
   {
      printf("PATCHFILE refused %s: %s\n", files[next].c_str(), error.empty() ? gPatchStatus.c_str() : error.c_str());
      refused++; // some fixtures are broken on purpose; the list in the log says which
      next++;
      return;
   }
   opened++;
   std::vector<std::string> out;
   CheckLoadedAgainstFile(files[next], file, true, out);
   losses += Report(out);
   loaded = true;
   wait = 12;
}
}

namespace app
{
// INFINITE_EDITOPSTEST drives each canvas edit through the same request the menu or key raises, then checks that
// undo gives the graph from before and redo gives the graph from after, and that a copy equals its original.
// Prints "EDITOPSTEST OK" or "EDITOPSTEST FAIL".
void FrameTest_EDITOPSTEST(int frameId, GLFWwindow* window)
{
   if (getenv("INFINITE_EDITOPSTEST") == nullptr || frameId < 4)
      return;
   static int op = 0, step = 0, wait = 0, failures = 0;
   static Snapshot before, after;
   static std::vector<std::string> types;
   static int filter = -1, shape = -1, constant = -1;
   static ImVec2 grab;
   const char* names[] = { "add", "connect", "disconnect", "delete", "duplicate", "copy+paste", "cut+paste",
                           "group", "ungroup", "bypass", "nudge", "drag" };
   constexpr int kOps = (int)(sizeof(names) / sizeof(names[0]));
   if (wait > 0)
   {
      wait--;
      return;
   }
   auto select = [&](std::initializer_list<int> indices)
   {
      gPendingSelect.clear();
      for (int i : indices)
         if (GraphNode* gn = FindNodeByIndex(i))
            gPendingSelect.push_back(gn->NodeId());
   };
   auto rememberTypes = [&]()
   {
      types.clear();
      for (GraphNode& gn : gNodes)
         types.push_back(gn.typeName);
   };
   // The real cursor moves too, or the window system's position overwrites the queued one.
   auto moveMouse = [&](float x, float y)
   {
      ImGui::GetIO().AddMousePosEvent(x, y);
      glfwSetCursorPos(window, x * ImGui_ImplGlfw_GetPointScale(), y * ImGui_ImplGlfw_GetPointScale());
   };
   if (op >= kOps)
   {
      printf("EDITOPSTEST %d ops, %d failures\n", kOps, failures);
      printf("%s\n", failures == 0 ? "EDITOPSTEST OK" : "EDITOPSTEST FAIL");
      fflush(stdout);
      glfwSetWindowShouldClose(window, 1);
      wait = 1 << 30;
      return;
   }
   const std::string name = names[op];
   if (step == 0) // build the same small patch for every op
   {
      NewPatch();
      shape = SpawnNode("Shape", "Source", 0.0f, 0.0f)->index;
      filter = SpawnNode("gaussianblur", "Effects", 420.0f, 0.0f)->index;
      constant = SpawnNode("Constant", "Modulators", 0.0f, 700.0f)->index;
      FindNodeByIndex(filter)->showParams = true; // its controls register once the body has drawn them
      std::string err;
      if (name != "connect" && !ConnectNodes(shape, 0, filter, 0, err))
         printf("EDITOPS setup cable refused: %s\n", err.c_str());
      step = 1;
      wait = 5;
   }
   else if (step == 1) // a driven control, a bypassed node, open params: what a copy must carry
   {
      for (const ParamRef& r : Modulation::Instance().FrameParams())
         if (r.nodeIndex == filter && !r.isBool && !r.isEnum)
         {
            Modulation::Instance().Bind(filter, r.paramIndex, constant, 0);
            break;
         }
      FindNodeByIndex(shape)->node->bypassed = true;
      if (Modulation::Instance().Links().empty())
      {
         printf("EDITOPS %s: setup could not bind the filter's control\n", name.c_str());
         failures++;
      }
      if (name == "ungroup")
         select({ shape, filter });
      step = 10;
      wait = 3;
   }
   else if (step == 10)
   {
      if (name == "ungroup")
         gRequestGroup = true;
      step = 11;
      wait = 5;
   }
   else if (step == 11) // select first: the canvas applies a selection after it has handled this frame's keys
   {
      if (name == "delete" || name == "bypass" || name == "nudge" || name == "drag")
         select({ filter });
      else if (name == "duplicate" || name == "copy+paste" || name == "cut+paste")
         select({ shape, filter, constant });
      else if (name == "group")
         select({ shape, filter });
      else if (name == "ungroup")
         for (GraphNode& gn : gNodes)
            if (gn.typeName == "Group")
               select({ gn.index });
      step = 2;
      wait = 4;
   }
   else if (step == 2)
   {
      rememberTypes();
      before = TakeSnapshot();
      std::string err;
      if (name == "add")
         SpawnNode("Shape", "Source", 800.0f, 400.0f);
      else if (name == "connect")
         ConnectNodes(shape, 0, filter, 0, err);
      else if (name == "disconnect")
      {
         PushUndoCheckpoint(); // what the canvas does before cutting a cable
         if (ImageCable* c = CableFor(*FindNodeByIndex(filter), 0))
            c->Disconnect();
      }
      else if (name == "delete")
         gRequestDelete = true;
      else if (name == "duplicate")
         gRequestDuplicate = true;
      else if (name == "copy+paste" || name == "cut+paste")
         (name == "cut+paste" ? gRequestCut : gRequestCopy) = true;
      else if (name == "group")
         gRequestGroup = true;
      else if (name == "ungroup")
         gRequestUngroup = true;
      else if (name == "bypass")
         gRequestBypass = true;
      else if (name == "nudge")
         ImGui::GetIO().AddKeyEvent(ImGuiKey_RightArrow, true);
      else if (name == "drag") // grab the node by its title and move it with the mouse
      {
         ed::SetCurrentEditor(gEditor);
         const ed::NodeId id = FindNodeByIndex(filter)->NodeId();
         const ImVec2 pos = ed::GetNodePosition(id);
         grab = ed::CanvasToScreen(ImVec2(pos.x + 3.0f, pos.y + 60.0f)); // the padding strip beside the controls
         ed::SetCurrentEditor(nullptr);
         glfwFocusWindow(window);
         moveMouse(grab.x, grab.y);
         step = 20;
         wait = 3;
         return;
      }
      step = 3;
      wait = 6;
   }
   else if (step >= 20) // press, move in two steps, release
   {
      ImGuiIO& io = ImGui::GetIO();
      if (step == 20)
         io.AddMouseButtonEvent(0, true);
      else if (step == 21)
         moveMouse(grab.x + 60.0f, grab.y + 40.0f);
      else if (step == 22)
         moveMouse(grab.x + 140.0f, grab.y + 90.0f);
      else
         io.AddMouseButtonEvent(0, false);
      step = step == 23 ? 4 : step + 1;
      wait = step == 4 ? 6 : 3;
   }
   else if (step == 3)
   {
      ImGui::GetIO().AddKeyEvent(ImGuiKey_RightArrow, false);
      if (name == "copy+paste" || name == "cut+paste")
      {
         gRequestPaste = true;
         wait = 6;
      }
      step = 4;
   }
   else if (step == 4)
   {
      rememberTypes();
      after = TakeSnapshot();
      if (after.items == before.items)
      {
         printf("EDITOPS %s: the edit changed nothing\n", name.c_str());
         failures++;
      }
      // A copy carries everything the original had.
      if (name == "duplicate" || name == "copy+paste")
      {
         const size_t n = gNodes.size() / 2;
         if (gNodes.size() != 6)
         {
            printf("EDITOPS %s: %zu nodes, expected 6\n", name.c_str(), gNodes.size());
            failures++;
         }
         for (size_t i = 0; i < n && gNodes.size() == 6; i++)
         {
            GraphNode &a = gNodes[i], &b = gNodes[i + n];
            std::vector<std::pair<std::string, std::string>> pa, pb;
            Patch::SaveParams(a.node.get(), pa);
            Patch::SaveParams(b.node.get(), pb);
            const bool same = a.typeName == b.typeName && pa == pb && a.node->bypassed == b.node->bypassed &&
                              a.showParams == b.showParams && a.showMiniViewport == b.showMiniViewport;
            if (!same)
            {
               printf("EDITOPS %s: copy of %s differs (params %d, bypass %d/%d, open %d/%d)\n", name.c_str(),
                      a.typeName.c_str(), (int)(pa == pb), (int)a.node->bypassed, (int)b.node->bypassed,
                      (int)a.showParams, (int)b.showParams);
               failures++;
            }
         }
         if (Modulation::Instance().Links().size() != 2)
         {
            printf("EDITOPS %s: %zu modulation links, expected 2\n", name.c_str(), Modulation::Instance().Links().size());
            failures++;
         }
      }
      Undo();
      step = 5;
      wait = 6;
   }
   else if (step == 5)
   {
      // A cut and its paste are two edits.
      if (name == "cut+paste")
      {
         Undo();
         wait = 6;
      }
      step = 6;
   }
   else if (step == 6)
   {
      failures += Compare((name + " undo").c_str(), before, TakeSnapshot(), types) ? 1 : 0;
      Redo();
      if (name == "cut+paste")
         Redo();
      step = 7;
      wait = 6;
   }
   else
   {
      failures += Compare((name + " redo").c_str(), after, TakeSnapshot(), types) ? 1 : 0;
      printf("EDITOPS %s done\n", name.c_str());
      step = 0;
      op++;
   }
}
}
