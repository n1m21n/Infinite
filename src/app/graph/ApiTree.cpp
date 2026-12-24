// The whole patch as one tree. Everything that is saved has an address (/nodes/kick/params/gain,
// /timeline/tracks/3/clips/12/notes/4/pitch), and the same few verbs read it, change it, search it, compare it with an
// earlier moment and watch it. The records are Patch::Data's own, so what the tree shows is exactly what a save keeps.
// Each record's fields are listed once (the Fields functions); reading, checking and writing all come from that list.
#include "app/graph/ApiRegistry.h"
#include "app/graph/ApiProof.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <type_traits>

#include "app/AppShared.h"
#include "core/PatchMerge.h"
#include "core/Transport.h"

namespace app::api
{
   namespace
   {
      // ---- one list of fields per record ------------------------------------------------------------------------
      constexpr double kAny = 1e18;

      template <class V> void Fields(V&& v, Patch::TransportRecord& r)
      {
         v("bpm", r.bpm, 1, 999);
         v("beats_per_bar", r.timeSigNum, 1, 64);
         v("beat_unit", r.timeSigDen, 1, 64);
         v("key", r.key, 0, 11);
         v("scale", r.scale, 0, 64);
      }
      template <class V> void Fields(V&& v, Arrange::Note& r)
      {
         v("start", r.start, 0, kAny);
         v("length", r.length, 1, kAny);
         v("pitch", r.pitch, 0, 127);
         v("vel", r.vel, 1, 127);
         v("relVel", r.relVel, 0, 127);
         v("chance", r.chance, 0, 1);
         v("mute", r.mute);
         v("gainDb", r.gainDb, -60, 12);
         v("pan", r.pan, -1, 1);
      }
      template <class V> void Fields(V&& v, Patch::ClipRecord& r)
      {
         v("name", r.name);
         v("start", r.startTick, 0, kAny);
         v("length", r.lengthTick, 1, kAny);
         v("enabled", r.enabled);
         v("fadeIn", r.fadeInTick, 0, kAny);
         v("fadeOut", r.fadeOutTick, 0, kAny);
         v("gainDb", r.gainDb, -100, 24);
         v("pan", r.pan, -1, 1);
         v("pitch", r.pitch, -24, 24);
         v("speed", r.speed, 0.01, 100);
         v("reverse", r.reverse);
         v("syncToTempo", r.syncToTempo);
         v("retrigger", r.retrigger);
         v("sampleBpm", r.sampleBpm, 1, 999);
         v("sourceOffsetSeconds", r.sourceOffsetSeconds, 0, kAny);
         v("opacity", r.opacity, 0, 1);
         v("blendMode", r.blendMode, -1, 64);
         v("brightness", r.colorBrightness, -1, 1);
         v("contrast", r.colorContrast, -1, 1);
         v("saturation", r.colorSaturation, 0, 2);
         v("colorR", r.colorR, 0, 1);
         v("colorG", r.colorG, 0, 1);
         v("colorB", r.colorB, 0, 1);
         v("transpose", r.transpose, -127, 127);
         v("velScale", r.velScale, 0, 4);
         v("swing", r.swing, 0, 1);
         v("chanceScale", r.chanceScale, 0, 1);
         v("midiLoop", r.midiLoop);
         v("contentOffset", r.contentOffset, -kAny, kAny);
         v("loopStart", r.loopStart, 0, kAny);
         v("loopLength", r.loopLength, 0, kAny);
         if (r.sessionScene >= 0)
         {
            v("followAction", r.followAction, 0, 16);
            v("followBars", r.followBars, 1, 4096);
            v("slotLoop", r.slotLoop);
            v("slotLoopTicks", r.slotLoopTicks, 0, kAny);
            v("slotQuantize", r.slotQuantize, -1, 32);
            v("slotLaunchMode", r.slotLaunchMode, 0, 8);
         }
      }
      template <class V> void Fields(V&& v, Patch::StreamRecord& r)
      {
         v("name", r.name);
         v("enabled", r.enabled);
         v("mute", r.mute);
         v("solo", r.solo);
         v("gainDb", r.gainDb, -100, 24);
         v("pan", r.pan, -1, 1);
         v("opacity", r.opacity, 0, 1);
         v("colorR", r.colorR, 0, 1);
         v("colorG", r.colorG, 0, 1);
         v("colorB", r.colorB, 0, 1);
         v("rowHeight", r.rowHeight, 0, 2000);
         v("scaleSnap", r.scaleSnap);
         v("drumRows", r.drumRows);
      }
      template <class V> void Fields(V&& v, Patch::MarkerRecord& r)
      {
         v("name", r.name);
         v("pos", r.posTick, 0, kAny);
         v("color", r.color, 0, 4294967295.0);
      }
      template <class V> void Fields(V&& v, Patch::TrackGroupRecord& r)
      {
         v("name", r.name);
         v("enabled", r.enabled);
         v("collapsed", r.collapsed);
         v("color", r.color, 0, 4294967295.0);
      }
      template <class V> void Fields(V&& v, Patch::SceneRecord& r)
      {
         v("name", r.name);
         v("tempo", r.tempo, 0, 999);
         v("quantize", r.quantize, -1, 32);
         v("additive", r.additive);
         v("followNext", r.followNext);
         v("followBars", r.followBars, 0, 4096);
      }
      template <class V> void Fields(V&& v, Patch::ArrangeSettingsRecord& r)
      {
         v("loopEnabled", r.loopEnabled);
         v("loopStart", r.loopStart, 0, kAny);
         v("loopEnd", r.loopEnd, 0, kAny);
         v("renderWidth", r.renderWidth, 16, 16384);
         v("renderHeight", r.renderHeight, 16, 16384);
         v("renderFps", r.renderFps, 1, 240);
         v("renderSampleRate", r.renderSampleRate, 8000, 192000);
         v("renderRangeStart", r.renderRangeStart, 0, kAny);
         v("renderRangeEnd", r.renderRangeEnd, 0, kAny);
      }

      struct ReadFields
      {
         json& out;
         template <class T> void operator()(const char* name, T& x, double = 0, double = 0)
         {
            if constexpr (std::is_same_v<T, float>)
               out[name] = std::isfinite(x) ? json(std::strtod(ShortFloat(x).c_str(), nullptr)) : json(nullptr);
            else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>)
               out[name] = x;
            else
               out[name] = (int64_t)x;
         }
         static std::string ShortFloat(float x)
         {
            char b[32];
            snprintf(b, sizeof b, "%.7g", (double)x);
            return b;
         }
      };

      struct WriteField
      {
         const std::string& want;
         const json& value;
         std::string& error;
         bool found = false;
         std::vector<std::string> names;

         template <class T> void operator()(const char* name, T& x, double lo = 0, double hi = 0)
         {
            names.push_back(name);
            if (want != name)
               return;
            found = true;
            if constexpr (std::is_same_v<T, bool>)
            {
               if (!value.is_boolean())
                  error = want + " is true or false";
               else
                  x = value.get<bool>();
            }
            else if constexpr (std::is_same_v<T, std::string>)
            {
               if (!value.is_string())
                  error = want + " is text";
               else
                  x = value.get<std::string>();
            }
            else
            {
               if (!value.is_number())
               {
                  error = want + " is a number";
                  return;
               }
               const double n = value.get<double>();
               if (n < lo || n > hi)
               {
                  char b[160];
                  snprintf(b, sizeof b, "%s goes from %g to %g; nearest is %g", name, lo, hi, n < lo ? lo : hi);
                  error = b;
                  return;
               }
               x = std::is_same_v<T, float> ? (T)n : (T)std::llround(n);
            }
         }
      };

      template <class R> json Read(const R& r)
      {
         json out = json::object();
         Fields(ReadFields{ out }, const_cast<R&>(r));
         return out;
      }
      template <class R> bool Write(R& r, const std::string& field, const json& value, std::string& error)
      {
         WriteField w{ field, value, error };
         Fields(w, r);
         if (!w.found)
         {
            error = "no '" + field + "' here; there is:";
            for (const std::string& n : w.names)
               error += " " + n;
         }
         return error.empty();
      }

      // ---- the patch as a tree ----------------------------------------------------------------------------------
      std::string Hex(uint64_t v)
      {
         char b[24];
         snprintf(b, sizeof b, "u%llx", (unsigned long long)v);
         return b;
      }
      // A node's lasting name: the one it was given, else its saved id. Never the index, which a later node can reuse.
      std::string KeyOf(const Patch::NodeRecord& n) { return n.id.empty() ? Hex(n.uid) : n.id; }

      // Patches hold 32-bit floats: the shortest decimal that is the same float, so 0.1 reads back as 0.1.
      double Tidy(double v)
      {
         const float f = (float)v;
         if (!std::isfinite(f) || std::fabs(v - (double)f) > std::fabs(v) * 1e-6)
            return v;
         char b[32];
         for (int digits = 6; digits <= 9; digits++)
         {
            snprintf(b, sizeof b, "%.*g", digits, (double)f);
            if (strtof(b, nullptr) == f)
               return strtod(b, nullptr);
         }
         return v;
      }

      json ParamValue(char kind, const std::string& text)
      {
         char* end = nullptr;
         if (kind == 'b')
            return text == "1" || text == "true";
         if (kind == 'i')
         {
            const long long n = strtoll(text.c_str(), &end, 10);
            return end != text.c_str() && *end == 0 ? json(n) : json(text);
         }
         if (kind == 'f')
         {
            const double n = strtod(text.c_str(), &end);
            return end != text.c_str() && *end == 0 && std::isfinite(n) ? json(Tidy(n)) : json(text);
         }
         if (kind == 'c')
         {
            json list = json::array();
            const char* at = text.c_str();
            for (double n = strtod(at, &end); end != at; n = strtod(at, &end))
            {
               list.push_back(Tidy(n));
               at = end;
            }
            return list;
         }
         return Patch::UnescapeText(text);
      }

      json Build(const Patch::Data& d)
      {
         json root = json::object();
         std::map<int, std::string> key;
         for (const Patch::NodeRecord& n : d.nodes)
            key[n.index] = KeyOf(n);
         const auto nameOf = [&](int index) { return key.count(index) ? key[index] : std::string(); };

         json& nodes = root["nodes"] = json::object();
         for (const Patch::NodeRecord& n : d.nodes)
         {
            json o = { { "type", n.typeName }, { "category", n.category }, { "uid", Hex(n.uid) }, { "index", n.index },
                       { "x", n.x }, { "y", n.y }, { "bypassed", n.bypassed }, { "params", json::object() } };
            for (const auto& [k, text] : n.params)
               if (k.size() > 2)
                  o["params"][k.substr(2)] = ParamValue(k[0], text);
            nodes[key[n.index]] = std::move(o);
         }

         // A wire is named by where it lands, since an input holds one: /wires/blur.in0.
         json& wires = root["wires"] = json::object();
         const auto wire = [&](const std::vector<Patch::CableRecord>& list, const char* kind)
         {
            for (const Patch::CableRecord& c : list)
            {
               std::string at = nameOf(c.dstIndex) + "." + (kind[0] == 'p' ? "in" : std::string(kind)) + std::to_string(c.dstSlot);
               while (wires.contains(at))
                  at += "+";
               wires[at] = { { "kind", kind }, { "from", nameOf(c.srcIndex) }, { "output", c.srcOutput },
                             { "to", nameOf(c.dstIndex) }, { "slot", c.dstSlot } };
            }
         };
         wire(d.cables, "picture");
         wire(d.geometry, "geometry");
         wire(d.audio, "audio");
         wire(d.notes, "notes");

         json& mods = root["modulation"] = json::object();
         for (const Patch::ModRecord& m : d.modulation)
            mods[nameOf(m.dstIndex) + "." + (m.dstKey.empty() ? std::to_string(m.dstParam) : m.dstKey)] =
               { { "from", nameOf(m.srcIndex) }, { "output", m.srcOutput }, { "lo", m.lo }, { "hi", m.hi }, { "curve", m.curve },
                 { "smoothMs", m.smoothMs }, { "enabled", m.enabled } };
         json& exprs = root["expressions"] = json::object();
         for (const Patch::ExprRecord& e : d.expressions)
            exprs[nameOf(e.dstIndex) + "." + (e.dstKey.empty() ? std::to_string(e.dstParam) : e.dstKey)] =
               { { "text", e.text }, { "curve", e.curve } };
         json& globals = root["globals"] = json::object();
         for (const Patch::GlobalRecord& g : d.globals)
            globals[g.name] = { { "expr", g.expr } };

         root["transport"] = Read(d.transport);
         json& line = root["timeline"] = json::object();
         json& tracks = line["tracks"] = json::object();
         json& scenes = root["session"]["scenes"] = json::object();
         for (size_t i = 0; i < d.scenes.size(); i++)
         {
            json o = Read(d.scenes[i]);
            o["slots"] = json::object();
            scenes[std::to_string(i)] = std::move(o);
         }
         static const char* kKinds[] = { "video", "audio", "midi" };
         for (const Patch::StreamRecord& s : d.streams)
         {
            json t = Read(s);
            t["type"] = kKinds[std::clamp(s.type, 0, 2)];
            t["clips"] = json::object();
            for (const Patch::ClipRecord& c : s.clips)
            {
               json o = Read(c);
               for (const Patch::NodeRecord& n : d.nodes)
                  if (c.srcUid != 0 && n.uid == c.srcUid)
                     o["node"] = KeyOf(n);
               if (s.type == Patch::kStreamMidi)
               {
                  o["notes"] = json::object();
                  for (const Arrange::Note& n : c.notes)
                     o["notes"][std::to_string(n.id)] = Read(n);
               }
               const std::string id = std::to_string(c.id);
               const std::string row = std::to_string(c.sessionScene);
               if (c.sessionScene < 0)
                  t["clips"][id] = std::move(o);
               else if (scenes.contains(row))
               {
                  o["track"] = std::to_string(s.id);
                  scenes[row]["slots"][id] = std::move(o);
               }
            }
            tracks[std::to_string(s.id)] = std::move(t);
         }
         line["markers"] = json::object();
         for (const Patch::MarkerRecord& m : d.markers)
            line["markers"][std::to_string(m.id)] = Read(m);
         line["groups"] = json::object();
         for (const Patch::TrackGroupRecord& g : d.trackGroups)
            line["groups"][std::to_string(g.id)] = Read(g);
         line["settings"] = Read(d.arrangeSettings);

         json& pads = root["performance"] = json::object();
         static const char* kPads[] = { "knob", "fader", "slider", "toggle", "xy" };
         for (size_t i = 0; i < d.performance.size(); i++)
         {
            const Patch::PerfRecord& p = d.performance[i];
            pads[std::to_string(i)] = { { "kind", kPads[std::clamp(p.kind, 0, 4)] }, { "label", p.label }, { "page", p.page },
                                        { "x", p.cellX }, { "y", p.cellY }, { "value", p.value }, { "value2", p.value2 },
                                        { "node", nameOf(p.dstIndex) }, { "midiChannel", p.midiChannel },
                                        { "midiController", p.midiController } };
         }
         return root;
      }

      std::vector<std::string> Split(const std::string& path)
      {
         std::vector<std::string> out;
         std::string part;
         for (const char c : path + "/")
            if (c != '/')
               part += c;
            else if (!part.empty())
            {
               out.push_back(part);
               part.clear();
            }
         return out;
      }
      std::string Join(const std::vector<std::string>& parts)
      {
         std::string s;
         for (const std::string& p : parts)
            s += "/" + p;
         return s.empty() ? "/" : s;
      }

      // Walks to an address. A node may be named by index, id, title or type there, as everywhere else in the API;
      // `parts` comes back with its lasting name.
      const json* Walk(const json& root, std::vector<std::string>& parts, std::string& error)
      {
         const json* at = &root;
         for (size_t i = 0; i < parts.size(); i++)
         {
            if (i == 1 && parts[0] == "nodes" && !at->contains(parts[1]))
            {
               std::string why;
               char* end = nullptr;
               const long n = strtol(parts[1].c_str(), &end, 10);
               const int index = *end == 0 ? (int)n : ResolveNode(parts[1], why);
               for (const auto& [k, node] : at->items())
                  if (node["index"] == index)
                  {
                     parts[1] = k;
                     break;
                  }
            }
            if (at->is_object() && at->contains(parts[i]))
            {
               at = &(*at)[parts[i]];
               continue;
            }
            error = "nothing at " + Join({ parts.begin(), parts.begin() + i + 1 });
            if (at->is_object())
            {
               error += "; there is:";
               size_t shown = 0;
               for (const auto& [k, _] : at->items())
                  if (shown++ < 30)
                     error += " " + k;
               if (shown == 0)
                  error += " nothing yet";
               else if (shown > 30)
                  error += " and " + std::to_string(shown - 30) + " more";
            }
            return nullptr;
         }
         return at;
      }

      // The same data with everything below `depth` levels summed up, so a big patch does not flood the reader.
      json Folded(const json& v, int depth)
      {
         if (!v.is_object())
            return v;
         if (depth <= 0)
            return v.empty() ? json::object() : json("{" + std::to_string(v.size()) + "}");
         json out = json::object();
         for (const auto& [k, x] : v.items())
            out[k] = Folded(x, depth - 1);
         return out;
      }

      // What differs. A thing that is new or gone is one line, not one per field.
      void Compare(const json& a, const json& b, const std::string& path, json& out)
      {
         if (a == b)
            return;
         if (!a.is_object() || !b.is_object())
         {
            out.push_back({ { "path", path }, { "was", a }, { "now", b } });
            return;
         }
         for (const auto& [k, x] : a.items())
            if (!b.contains(k))
               out.push_back({ { "path", path + "/" + k }, { "removed", Folded(x, 1) } });
            else if (k != "index")
               Compare(x, b[k], path + "/" + k, out);
         for (const auto& [k, x] : b.items())
            if (!a.contains(k))
               out.push_back({ { "path", path + "/" + k }, { "added", Folded(x, 1) } });
      }
      json Limited(json changes, size_t most = 200)
      {
         json out = { { "count", changes.size() } };
         if (changes.size() > most)
         {
            changes.erase(changes.begin() + (long)most, changes.end());
            out["note"] = "first " + std::to_string(most) + " shown; pass `under` to look at one part";
         }
         out["changes"] = std::move(changes);
         return out;
      }

      // ---- search: "type=Light and params.intensity>2" ----------------------------------------------------------
      struct Test
      {
         std::string field, op, text;
         double number = 0;
         bool numeric = false, orBefore = false;
      };

      bool ParseWhere(const std::string& text, std::vector<Test>& tests, std::string& error)
      {
         size_t at = 0;
         bool nextOr = false;
         while (at < text.size())
         {
            size_t a = text.find(" and ", at), o = text.find(" or ", at);
            const size_t end = std::min({ a, o, text.size() });
            std::string one = text.substr(at, end - at);
            const size_t op = one.find_first_of("=<>!~");
            const auto trim = [](std::string s)
            {
               const size_t b = s.find_first_not_of(" \t\"'"), e = s.find_last_not_of(" \t\"'");
               return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
            };
            if (op == std::string::npos || trim(one.substr(0, op)).empty())
            {
               error = "cannot read '" + one + "'; write field, a sign (= != > < >= <= or ~ for contains) and a value, joined by and / or";
               return false;
            }
            Test t;
            t.orBefore = nextOr;
            t.field = trim(one.substr(0, op));
            const bool two = op + 1 < one.size() && one[op + 1] == '=';
            t.op = one.substr(op, two ? 2 : 1);
            if (t.op == "==")
               t.op = "=";
            t.text = trim(one.substr(op + (two ? 2 : 1)));
            char* stop = nullptr;
            t.number = strtod(t.text.c_str(), &stop);
            t.numeric = !t.text.empty() && *stop == 0;
            tests.push_back(t);
            if (end == text.size())
               break;
            nextOr = o == end;
            at = end + (nextOr ? 4 : 5);
         }
         return true;
      }

      std::string Low(std::string s)
      {
         for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
         return s;
      }

      bool Passes(const std::string& name, const json& item, const std::vector<Test>& tests)
      {
         bool ok = true;
         for (const Test& t : tests)
         {
            const json* v = &item;
            json self = name;
            if (t.field == "id")
               v = &self;
            else
               for (size_t at = 0; v != nullptr && at <= t.field.size();)
               {
                  const size_t dot = std::min(t.field.find('.', at), t.field.size());
                  const std::string part = t.field.substr(at, dot - at);
                  v = v->is_object() && v->contains(part) ? &(*v)[part] : nullptr;
                  at = dot + 1;
               }
            bool pass = false;
            if (v == nullptr)
               pass = false;
            else if (v->is_number() && t.numeric)
            {
               const double n = v->get<double>();
               pass = t.op == "=" ? std::abs(n - t.number) < 1e-6 : t.op == "!=" ? std::abs(n - t.number) >= 1e-6
                    : t.op == ">" ? n > t.number : t.op == "<" ? n < t.number : t.op == ">=" ? n >= t.number
                    : t.op == "<=" ? n <= t.number : false;
            }
            else
            {
               const std::string s = Low(v->is_string() ? v->get<std::string>() : v->dump()), w = Low(t.text);
               pass = t.op == "~" ? s.find(w) != std::string::npos : t.op == "=" ? s == w : t.op == "!=" ? s != w : false;
            }
            ok = t.orBefore ? (ok || pass) : (ok && pass);
         }
         return ok;
      }

      // Anything with its own address one level under a collection: a node, a clip, a note.
      bool IsCollection(const std::string& name)
      {
         static const std::set<std::string> k = { "nodes", "wires", "modulation", "expressions", "globals", "tracks", "clips",
                                                  "notes", "markers", "groups", "scenes", "slots", "performance" };
         return k.count(name) > 0;
      }
      void Items(const json& v, const std::string& path, const std::string& last, bool all,
                 const std::function<void(const std::string&, const std::string&, const json&)>& each)
      {
         if (!v.is_object())
            return;
         for (const auto& [k, x] : v.items())
         {
            const std::string at = (path == "/" ? "" : path) + "/" + k;
            if (IsCollection(last))
               each(at, k, x);
            if (x.is_object() && k != "params" && (all || !IsCollection(last)))
               Items(x, at, k, all, each);
         }
      }

      // ---- commands ---------------------------------------------------------------------------------------------
      bool Get(const json& p, json& out, std::string& error)
      {
         const json root = Build(BuildPatchData());
         std::vector<std::string> parts = Split(p.value("path", std::string("/")));
         const json* at = Walk(root, parts, error);
         if (at == nullptr)
            return false;
         out = { { "path", Join(parts) }, { "value", Folded(*at, p.value("depth", 2)) } };
         return true;
      }

      bool FindIn(const json& p, json& out, std::string& error)
      {
         const json root = Build(BuildPatchData());
         std::vector<std::string> parts = Split(p.value("under", std::string("/nodes")));
         const json* at = Walk(root, parts, error);
         std::vector<Test> tests;
         if (at == nullptr || !ParseWhere(p.value("where", std::string()), tests, error))
            return false;
         const size_t most = (size_t)p.value("count", 50);
         size_t total = 0;
         out["items"] = json::array();
         Items(*at, Join(parts), parts.empty() ? "" : parts.back(), p.value("deep", parts.empty()),
               [&](const std::string& path, const std::string& name, const json& item)
               {
                  if (!Passes(name, item, tests))
                     return;
                  if (++total > most)
                     return;
                  json one = { { "path", path } };
                  if (p.contains("show") && p["show"].is_array())
                     for (const json& f : p["show"])
                     {
                        std::vector<std::string> sub;
                        const json* v = &item;
                        for (const std::string& s : Split([&] { std::string t = f.is_string() ? f.get<std::string>() : ""; std::replace(t.begin(), t.end(), '.', '/'); return t; }()))
                           v = v != nullptr && v->is_object() && v->contains(s) ? &(*v)[s] : nullptr;
                        one[f.is_string() ? f.get<std::string>() : f.dump()] = v == nullptr ? json(nullptr) : Folded(*v, 1);
                     }
                  else
                     for (const char* f : { "type", "name", "kind", "pitch", "start" })
                        if (item.is_object() && item.contains(f))
                           one[f] = item[f];
                  out["items"].push_back(std::move(one));
               });
         out["total"] = total;
         return true;
      }

      // Changes the arrangement through its saved form and leaves one timeline undo step, which never rebuilds the graph.
      bool EditTimeline(const std::function<bool(Patch::Data&)>& op)
      {
         Patch::Data d;
         ArrangeModelToPatchData(gArrange, d);
         if (!op(d))
            return false;
         const Arrange::Model before = gArrange;
         Arrange::Model next = gArrange;
         PatchDataToArrangeModel(d, next);
         next.nextId = std::max(next.nextId, before.nextId);
         next.revision = before.revision + 1;
         next.midiRevision = before.midiRevision;
         gArrange = std::move(next);
         PushArrangeUndoSnapshot(before);
         ArrangeCommitEdit();
         return true;
      }

      Patch::ClipRecord* ClipOf(Patch::Data& d, const std::string& id)
      {
         for (Patch::StreamRecord& s : d.streams)
            for (Patch::ClipRecord& c : s.clips)
               if (std::to_string(c.id) == id)
                  return &c;
         return nullptr;
      }

      bool Overlaps(const Patch::Data& d, std::string& error)
      {
         for (const Patch::StreamRecord& s : d.streams)
         {
            std::vector<const Patch::ClipRecord*> on;
            for (const Patch::ClipRecord& c : s.clips)
               if (c.sessionScene < 0)
                  on.push_back(&c);
            std::sort(on.begin(), on.end(), [](auto* a, auto* b) { return a->startTick < b->startTick; });
            for (size_t i = 1; i < on.size(); i++)
               if (on[i - 1]->startTick + on[i - 1]->lengthTick > on[i]->startTick)
               {
                  error = "clip " + std::to_string(on[i - 1]->id) + " would cover clip " + std::to_string(on[i]->id) +
                          " (starts at tick " + std::to_string(on[i]->startTick) + ")";
                  return true;
               }
         }
         return false;
      }

      bool SetAt(const std::vector<std::string>& at, const json& value, json& out, std::string& error)
      {
         const size_t n = at.size();
         const std::string field = at.back();
         if (at[0] == "nodes" && n >= 3)
         {
            const int index = [&]
            {
               for (const GraphNode& gn : gNodes)
                  if (gn.patchId == at[1] || Hex(gn.uid) == at[1])
                     return gn.index;
               return -1;
            }();
            if (at[2] == "params" && n == 4)
               return HandleRpcCommand("set", { { "node", index }, { "key", field }, { "value", value } }, out, error);
            if (field == "bypassed")
               return HandleRpcCommand("bypass", { { "node", index }, { "on", value } }, out, error);
            if (field == "x" || field == "y")
            {
               json pos;
               if (!HandleRpcCommand("get_node_position", { { "node", index } }, pos, error))
                  return false;
               pos[field] = value;
               return HandleRpcCommand("set_node_position", { { "node", index }, { "x", pos["x"] }, { "y", pos["y"] } }, out, error);
            }
            error = "a node's " + field + " is fixed; its params, x, y and bypassed can be set";
            return false;
         }
         if (at[0] == "transport" && n == 2)
         {
            Patch::TransportRecord t = BuildPatchData().transport;
            if (!Write(t, field, value, error))
               return false;
            PushUndoCheckpoint("Transport");
            Transport::Instance().SetTempo(t.bpm);
            Transport::Instance().SetTimeSignature(t.timeSigNum, t.timeSigDen);
            Transport::Instance().SetKey(t.key);
            Transport::Instance().SetScale(t.scale);
            gPatchDirty = true;
            return true;
         }
         if (at[0] == "timeline" || at[0] == "session")
            return EditTimeline([&](Patch::Data& d)
            {
               const std::string& kind = at[1];
               bool done = false;
               if (kind == "settings" && n == 3)
                  return Write(d.arrangeSettings, field, value, error);
               if (kind == "markers" && n == 4)
                  for (Patch::MarkerRecord& m : d.markers)
                     if (std::to_string(m.id) == at[2])
                        return Write(m, field, value, error);
               if (kind == "groups" && n == 4)
                  for (Patch::TrackGroupRecord& g : d.trackGroups)
                     if (std::to_string(g.id) == at[2])
                        return Write(g, field, value, error);
               if (kind == "scenes" && n == 4)
                  return Write(d.scenes[(size_t)atoi(at[2].c_str())], field, value, error);
               if (kind == "tracks" && n == 4)
                  for (Patch::StreamRecord& s : d.streams)
                     if (std::to_string(s.id) == at[2])
                        return Write(s, field, value, error);
               if (n >= 6 && (at[3] == "clips" || at[3] == "slots"))
                  if (Patch::ClipRecord* c = ClipOf(d, at[4]))
                  {
                     if (n == 6)
                        done = Write(*c, field, value, error);
                     else if (n == 8 && at[5] == "notes")
                        for (Arrange::Note& note : c->notes)
                           if (std::to_string(note.id) == at[6])
                              done = Write(note, field, value, error);
                     return done && !Overlaps(d, error);
                  }
               if (error.empty())
                  error = Join(at) + " is not one value; set a field of it";
               return false;
            });
         error = "/" + at[0] + " is changed with its own command: " +
                 (at[0] == "wires" ? "connect, disconnect" : at[0] == "modulation" ? "mod, unmod, mod_curve"
                  : at[0] == "expressions" ? "expr" : at[0] == "performance" ? "perf" : "see `infinite api`");
         return false;
      }

      bool Set(const json& p, json& out, std::string& error)
      {
         // One value, or many at once: { "values": { path: value, ... } }.
         json many = p.value("values", json::object());
         if (p.contains("path"))
            many[p["path"].get<std::string>()] = p.value("value", json());
         if (!many.is_object() || many.empty())
         {
            error = "say what to set: path and value, or values: {path: value}";
            return false;
         }
         const json root = Build(BuildPatchData());
         std::vector<std::pair<std::vector<std::string>, json>> todo;
         json was = json::object();
         for (const auto& [path, value] : many.items())
         {
            std::vector<std::string> parts = Split(path);
            const json* now = Walk(root, parts, error);
            if (now == nullptr)
               return false;
            if (parts.empty())
            {
               error = "say which value";
               return false;
            }
            // Someone else may have changed it since the caller looked. Their change is not written over.
            if (p.contains("was") && many.size() == 1 && *now != p["was"])
            {
               error = Join(parts) + " is now " + now->dump() + ", not " + p["was"].dump() + "; nothing was changed";
               return false;
            }
            was[Join(parts)] = *now;
            todo.push_back({ parts, value });
         }
         const auto apply = [&]
         {
            for (const auto& [parts, value] : todo)
            {
               json r;
               if (!SetAt(parts, value, r, error))
                  return false;
            }
            return true;
         };
         if (todo.size() == 1)
         {
            if (!apply())
               return false;
         }
         else
         {
            const bool outer = gSuppressUndoCheckpoints;
            PushUndoCheckpoint("Set values");
            const size_t depth = gUndoStack.size();
            gSuppressUndoCheckpoints = true;
            const bool ok = apply();
            gSuppressUndoCheckpoints = outer;
            if (!ok)
            {
               if (!outer && gUndoStack.size() == depth)
               {
                  Undo();
                  gRedoStack.clear();
               }
               error += "; nothing was changed";
               return false;
            }
         }
         const json after = Build(BuildPatchData());
         out["set"] = json::array();
         for (auto& [parts, value] : todo)
         {
            std::string ignored;
            const json* now = Walk(after, parts, ignored);
            const std::string path = Join(parts);
            out["set"].push_back({ { "path", path }, { "was", was[path] }, { "now", now != nullptr ? *now : json(nullptr) } });
         }
         return true;
      }

      bool Remove(const json& p, json& out, std::string& error)
      {
         const json root = Build(BuildPatchData());
         std::vector<std::string> at = Split(p["path"].get<std::string>());
         const json* item = Walk(root, at, error);
         if (item == nullptr)
            return false;
         out["removed"] = Join(at);
         if (at.size() == 2 && at[0] == "nodes")
            return HandleRpcCommand("remove", { { "node", (*item)["index"] } }, out, error);
         if (at.size() == 2 && at[0] == "wires")
         {
            json args = { { "dst", root["nodes"][(*item)["to"].get<std::string>()]["index"] }, { "slot", (*item)["slot"] } };
            return HandleRpcCommand("disconnect", args, out, error);
         }
         const auto drop = [&](auto& list, const std::string& id)
         {
            const size_t before = list.size();
            list.erase(std::remove_if(list.begin(), list.end(), [&](const auto& x) { return std::to_string(x.id) == id; }), list.end());
            return list.size() != before;
         };
         if (at.size() >= 3 && (at[0] == "timeline" || at[0] == "session") && at[1] != "settings")
            return EditTimeline([&](Patch::Data& d)
            {
               if (at.size() == 3 && at[1] == "markers")
                  return drop(d.markers, at[2]);
               if (at.size() == 3 && at[1] == "tracks")
                  return drop(d.streams, at[2]);
               if (at.size() == 5)
                  for (Patch::StreamRecord& s : d.streams)
                     if (drop(s.clips, at[4]))
                        return true;
               if (at.size() == 7 && at[5] == "notes")
                  if (Patch::ClipRecord* c = ClipOf(d, at[4]))
                     return drop(c->notes, at[6]);
               error = Join(at) + " cannot be removed on its own";
               return false;
            });
         error = Join(at) + " cannot be removed here";
         return false;
      }

      // Copies of notes, or new ones, straight from data.
      bool AddNotes(const json& p, json& out, std::string& error)
      {
         const json root = Build(BuildPatchData());
         std::vector<std::string> at = Split(p["path"].get<std::string>());
         const json* list = Walk(root, at, error);
         if (list == nullptr)
            return false;
         const bool notes = at.back() == "notes", markers = at.back() == "markers";
         if (!notes && !markers)
         {
            error = "add here takes a clip's notes or the timeline's markers; nodes are added with `add`, clips and tracks with `timeline`";
            return false;
         }
         json items = p["items"].is_array() ? p["items"] : json::array({ p["items"] });
         out["added"] = json::array();
         return EditTimeline([&](Patch::Data& d)
         {
            Patch::ClipRecord* c = notes ? ClipOf(d, at[4]) : nullptr;
            for (const json& one : items)
            {
               if (!one.is_object())
               {
                  error = "each item is an object of fields";
                  return false;
               }
               Arrange::Note note;
               Patch::MarkerRecord marker;
               for (const auto& [k, v] : one.items())
                  if (!(notes ? Write(note, k, v, error) : Write(marker, k, v, error)))
                     return false;
               if (c != nullptr)
               {
                  note.id = c->nextNoteId++;
                  c->notes.push_back(note);
                  out["added"].push_back(Join(at) + "/" + std::to_string(note.id));
               }
               else
               {
                  marker.id = std::max(gArrange.nextId, d.arrangeSettings.nextId);
                  d.arrangeSettings.nextId = marker.id + 1;
                  d.markers.push_back(marker);
                  out["added"].push_back(Join(at) + "/" + std::to_string(marker.id));
               }
            }
            if (c != nullptr)
               std::stable_sort(c->notes.begin(), c->notes.end(), [](const Arrange::Note& a, const Arrange::Note& b) { return a.start < b.start; });
            else
               std::stable_sort(d.markers.begin(), d.markers.end(), [](const auto& a, const auto& b) { return a.posTick < b.posTick; });
            return true;
         });
      }

      // ---- moments: save one, go back to it, compare with it ------------------------------------------------------
      struct Moment
      {
         Patch::Data patch;
         GestureRecorder::PlaybackMap gestures;
         size_t nodes = 0;
      };
      std::map<std::string, Moment>& Moments()
      {
         static std::map<std::string, Moment> m;
         return m;
      }
      constexpr size_t kMostMoments = 24;

      bool NoMoment(const std::string& name, std::string& error)
      {
         if (Moments().count(name))
            return false;
         error = "no moment called '" + name + "'; saved:";
         for (const auto& [k, _] : Moments())
            error += " " + k;
         if (Moments().empty())
            error += " none";
         return true;
      }

      bool Keep(const json& p, json& out, std::string& error)
      {
         const std::string name = p["name"].get<std::string>();
         if (name == "now" || name.empty() || (!Moments().count(name) && Moments().size() >= kMostMoments))
         {
            error = name.empty() || name == "now" ? "pick another name" : "24 moments are kept at most; drop one with moment.drop";
            return false;
         }
         Moment m;
         m.patch = BuildPatchData();
         m.gestures = GestureRecorder::Instance().Playbacks();
         m.nodes = m.patch.nodes.size();
         Moments()[name] = std::move(m);
         out = { { "saved", name } };
         return true;
      }

      // Goes back through Undo itself, so everything Undo keeps safe (node numbers, open documents) is kept here too.
      // The step before is one undo away.
      bool GoTo(const Moment& m, const char* label, std::string& error)
      {
         if (ShowLockBlocks())
         {
            error = "the show is locked";
            return false;
         }
         const bool outer = gSuppressUndoCheckpoints;
         gSuppressUndoCheckpoints = false;
         PushUndoCheckpoint(label);
         gSuppressUndoCheckpoints = outer;
         UndoEntry e;
         e.patch = m.patch;
         e.gestures = m.gestures;
         e.label = label;
         gUndoStack.push_back(std::move(e));
         Undo();
         gRedoStack.clear();
         return true;
      }

      bool Back(const json& p, json& out, std::string& error)
      {
         const std::string name = p["name"].get<std::string>();
         if (NoMoment(name, error))
            return false;
         json changes = json::array();
         const json was = Build(BuildPatchData());
         if (!GoTo(Moments()[name], "Go to moment", error))
            return false;
         Compare(was, Build(BuildPatchData()), "", changes);
         out = Limited(changes, 40);
         out["at"] = name;
         return true;
      }

      bool Diff(const json& p, json& out, std::string& error)
      {
         const std::string from = p["from"].get<std::string>(), to = p.value("to", std::string("now"));
         for (const std::string& n : { from, to })
            if (n != "now" && NoMoment(n, error))
               return false;
         const json a = Build(from == "now" ? BuildPatchData() : Moments()[from].patch);
         const json b = Build(to == "now" ? BuildPatchData() : Moments()[to].patch);
         std::vector<std::string> under = Split(p.value("under", std::string("/"))), same = under;
         std::string none;
         const json* x = Walk(a, under, none);
         const json* y = Walk(b, same, none);
         if (x == nullptr && y == nullptr)
         {
            error = "neither moment has " + Join(under);
            return false;
         }
         json changes = json::array();
         const json empty = json::object();
         Compare(x != nullptr ? *x : empty, y != nullptr ? *y : empty, under.empty() ? "" : Join(under), changes);
         out = Limited(changes);
         return true;
      }

      // Runs calls, says what they changed, then puts everything back.
      bool TryIt(const json& calls, const std::function<void(bool, const json&, const std::string&)>& during, std::string& error)
      {
         Moment before;
         before.patch = BuildPatchData();
         before.gestures = GestureRecorder::Instance().Playbacks();
         const std::deque<UndoEntry> undo = gUndoStack, redo = gRedoStack;
         const bool dirty = gPatchDirty;
         json r;
         std::string why;
         const bool ok = HandleRpcCommand("batch", { { "calls", calls } }, r, why);
         during(ok, r, why);
         const bool back = !ok || GoTo(before, "Try", error);
         gUndoStack = undo;
         gRedoStack = redo;
         gPatchDirty = dirty;
         return back;
      }

      bool Try(const json& p, json& out, std::string& error)
      {
         const json was = Build(BuildPatchData());
         return TryIt(p["calls"], [&](bool ok, const json& r, const std::string& why)
         {
            json changes = json::array(), looks = json::array();
            if (ok)
            {
               Compare(was, Build(BuildPatchData()), "", changes);
               for (const json& c : p.value("then", json::array()))
               {
                  json one;
                  std::string e;
                  const bool good = c.is_object() && HandleRpcCommand(c.value("method", std::string()), c.value("params", json::object()), one, e);
                  looks.push_back(good ? one : json{ { "error", e.empty() ? "each step is {method, params}" : e } });
               }
            }
            out = Limited(changes);
            out["works"] = ok;
            if (!ok)
               out["why_not"] = why;
            else
               out["results"] = r["results"];
            if (!looks.empty())
               out["then"] = looks;
         }, error);
      }

      // ---- joining two edits of one patch -------------------------------------------------------------------------
      // A saved moment, "now", patch text or a patch file.
      bool PatchOf(const std::string& what, Patch::Data& data, std::string& error)
      {
         const bool text = what.rfind("infinite-patch", 0) == 0;
         if (!text && what.find(".inf") == std::string::npos)
         {
            if (what != "now" && NoMoment(what, error))
               return false;
            data = what == "now" ? BuildPatchData() : Moments()[what].patch;
            return true;
         }
         if (!(text ? Patch::ReadText(what, data, error) : Patch::Read(what, data, error)))
            return false;
         std::vector<Headless::Issue> issues;
         const PatchSchema::Env env = MakeSchemaEnv(false);
         PatchSchema::Resolve(data, env, issues);
         if (issues.empty())
            PatchSchema::ResolveKeys(data, env, issues);
         if (!issues.empty())
            error = issues[0].message;
         return issues.empty();
      }

      bool Merge(const json& p, json& out, std::string& error)
      {
         Patch::Data side[3];
         const char* names[3] = { "base", "mine", "theirs" };
         for (int i = 0; i < 3; i++)
            if (!PatchOf(p.value(names[i], std::string("now")), side[i], error))
            {
               error = std::string(names[i]) + ": " + error;
               return false;
            }
         // Controls a cable, a formula or a recorded movement moves, on any side.
         std::set<std::pair<int, int>> moved;
         for (const Patch::Data& d : side)
         {
            for (const auto& m : d.modulation) moved.insert({ m.dstIndex, m.dstParam });
            for (const auto& e : d.expressions) moved.insert({ e.dstIndex, e.dstParam });
            for (const auto& g : d.gestures) moved.insert({ g.dstIndex, g.dstParam });
         }
         std::vector<Patch::MergeConflict> conflicts;
         const Patch::Data joined = Patch::Merge(side[0], side[1], side[2], conflicts, [&](const Patch::NodeRecord& n, const std::string& key)
         {
            const GraphNode* gn = FindNodeByIndex(n.index);
            return gn != nullptr && gn->uid == n.uid && moved.count({ n.index, ParamIndexOfKeyOnNode(*gn, key) }) > 0;
         });
         json changes = json::array();
         Compare(Build(side[1]), Build(joined), "", changes);
         out = Limited(changes);
         out["clean"] = conflicts.empty();
         out["conflicts"] = json::array();
         for (const Patch::MergeConflict& c : conflicts)
            out["conflicts"].push_back({ { "where", c.where }, { "base", c.base }, { "mine", c.mine }, { "theirs", c.theirs } });
         if (const std::string keep = p.value("keep", std::string()); !keep.empty())
         {
            if (keep == "now" || (!Moments().count(keep) && Moments().size() >= kMostMoments))
            {
               error = keep == "now" ? "pick another name" : "24 moments are kept at most; drop one with moment.drop";
               return false;
            }
            Moments()[keep] = { joined, GestureRecorder::Instance().Playbacks(), joined.nodes.size() };
            out["kept"] = keep;
         }
         else
         {
            std::string text;
            Patch::WriteText(joined, text);
            out["patch"] = std::move(text);
         }
         return true;
      }

      // ---- watching -----------------------------------------------------------------------------------------------
      struct Watch
      {
         std::string under;
         json last;
         unsigned long long steps = 0;
      };
      std::map<int, Watch>& Watches()
      {
         static std::map<int, Watch> w;
         return w;
      }
      unsigned long long StepsSoFar() { return gHistoryDropped + gUndoStack.size(); }

      bool WatchCmd(const json& p, json& out, std::string& error)
      {
         static int sNext = 1;
         const json root = Build(BuildPatchData());
         if (!p.contains("id"))
         {
            Watch w;
            std::vector<std::string> parts = Split(p.value("under", std::string("/")));
            const json* at = Walk(root, parts, error);
            if (at == nullptr)
               return false;
            if (Watches().size() >= 32)
               Watches().erase(Watches().begin());
            w.under = Join(parts);
            w.last = *at;
            w.steps = StepsSoFar();
            const int id = sNext++;
            Watches()[id] = std::move(w);
            out = { { "id", id }, { "under", Join(parts) }, { "next", "call watch with this id to get what changed since" } };
            return true;
         }
         const int id = p["id"].get<int>();
         if (!Watches().count(id))
         {
            error = "no watch " + std::to_string(id) + "; start one without an id";
            return false;
         }
         Watch& w = Watches()[id];
         std::vector<std::string> parts = Split(w.under);
         std::string gone;
         const json* at = Walk(root, parts, gone);
         const json now = at != nullptr ? *at : json::object();
         json changes = json::array();
         Compare(w.last, now, w.under == "/" ? "" : w.under, changes);
         out = Limited(changes);
         // Whose steps they were, read from the undo history: an agent's entries carry its mark.
         int agent = 0, person = 0;
         const unsigned long long steps = StepsSoFar();
         for (unsigned long long i = 0; i < std::min<unsigned long long>(steps > w.steps ? steps - w.steps : 0, gUndoStack.size()); i++)
            (gUndoStack[gUndoStack.size() - 1 - (size_t)i].agent ? agent : person)++;
         if (!changes.empty())
            out["by"] = agent && person ? "both" : agent ? "agent" : person ? "person" : "unknown";
         w.last = now;
         w.steps = steps;
         return true;
      }
   }

   bool TryCalls(const json& calls, const std::function<void(bool, const json&, const std::string&)>& during, std::string& error) { return TryIt(calls, during, error); }

   json PatchTree(const Patch::Data& data) { return Build(data); }
   json TreeChanges(const json& a, const json& b)
   {
      json changes = json::array();
      Compare(a, b, "", changes);
      return changes;
   }
   std::string NodeKey(const Patch::Data& data, int index)
   {
      for (const Patch::NodeRecord& n : data.nodes)
         if (n.index == index)
            return KeyOf(n);
      return {};
   }
   bool MomentText(const std::string& name, std::string& text, std::string& error)
   {
      if (name != "now" && NoMoment(name, error))
         return false;
      if (Patch::WriteText(name == "now" ? BuildPatchData() : Moments()[name].patch, text))
         return true;
      error = "the patch could not be written as text";
      return false;
   }
   namespace
   {
      struct SetAside
      {
         Moment piece;
         std::deque<UndoEntry> undo, redo;
         bool dirty = false;
      };
      SetAside gAside;
   }
   void PutAside()
   {
      gAside.piece.patch = BuildPatchData();
      gAside.piece.gestures = GestureRecorder::Instance().Playbacks();
      gAside.undo = gUndoStack, gAside.redo = gRedoStack, gAside.dirty = gPatchDirty;
   }
   bool TakeBack(std::string& error)
   {
      const bool back = GoTo(gAside.piece, "Proof", error);
      gUndoStack = std::move(gAside.undo), gRedoStack = std::move(gAside.redo), gPatchDirty = gAside.dirty;
      gAside = SetAside();
      return back;
   }

   void DeclareTree()
   {
      const auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, Run run,
                          bool edits = false, Cost cost = Cost::Instant)
      {
         Command c{ name, "tree", about, args, returns, example, edits, cost, std::move(run), {} };
         c.ownUndo = true;
         Declare(std::move(c), "src/app/graph/ApiTree.cpp");
      };
      add("tree.get", "Read anything in the patch by its address: / shows the parts, /nodes/kick/params/gain one value",
          "path:text=/ depth:int[0,12]=2 {levels to open; deeper parts show as {how many}}", "path, value", R"j({"path":"/"})j", Get);
      add("tree.find", "Search the patch by rule: nodes by type or setting, notes by pitch, clips by length",
          "where:text {type=Light and params.intensity>2; signs = != > < >= <= and ~ for contains} under:text=/nodes deep:bool=false "
          "{look inside items too} show:list {fields to return} count:int[1,2000]=50", "items, total",
          R"j({"where":"type~cube or type~sphere","show":["type","params.detail"]})j", FindIn);
      add("tree.set", "Change one value by its address, or many as one step, all or none",
          "path:text value:any was:any {refuse if it is no longer this} values:object {path: value}", "set: path, was, now",
          R"j({"path":"/transport/bpm","value":124})j", Set, true);
      add("tree.add", "Add notes to a clip or markers to the timeline from data",
          "path:text! {ends in /notes or /markers} items:any! {one or a list}", "added",
          R"j({"path":"/timeline/markers","items":[{"name":"Drop","pos":15360}]})j", AddNotes, true);
      add("tree.remove", "Remove a node, wire, track, clip, slot, note or marker by its address", "path:text!", "removed", "", Remove, true);
      add("tree.diff", "What changed between two saved moments, or between one and now",
          "from:text! to:text=now under:text=/", "changes, count", R"j({"from":"now"})j", Diff);
      add("tree.merge", "Join two edits of one patch: what only one side changed is taken from that side, down to one control of one node. Changes nothing itself: open the answer, or keep it and use moment.back",
          "base:text! {the patch both started from: a name given to moment.keep, a patch file, or patch text} theirs:text! {the same} mine:text=now {the same; it wins where both changed one thing} keep:text {save the joined patch as this moment}",
          "clean, conflicts, changes against mine, patch", R"j({"base":"start","theirs":"their-version.inf"})j", Merge);
      add("tree.try", "Run commands, report what they would change, and put everything back",
          "calls:list! {method, params} then:list {calls to run while the change is in, such as measure.picture}",
          "works, changes, results, then", R"j({"calls":[{"method":"tree.set","params":{"path":"/transport/bpm","value":90}}]})j", Try, false, Cost::Cook);
      add("moment.keep", "Save the patch as it is now under a name, in memory", "name:text!", "saved", R"j({"name":"before"})j", Keep);
      add("moment.back", "Go back to a saved moment; one undo returns", "name:text!", "changes", "", Back, true, Cost::Cook);
      add("moment.list", "Saved moments", "", "moments", "{}",
          [](const json&, json& out, std::string&)
          {
             out["moments"] = json::array();
             for (const auto& [k, m] : Moments())
                out["moments"].push_back({ { "name", k }, { "nodes", m.nodes } });
             return true;
          });
      add("moment.drop", "Forget a saved moment", "name:text!", "dropped", "",
          [](const json& p, json& out, std::string& error)
          {
             const std::string name = p["name"].get<std::string>();
             if (NoMoment(name, error))
                return false;
             Moments().erase(name);
             out["dropped"] = name;
             return true;
          });
      add("watch", "Follow a part of the patch: call once to start, then with the id for what changed since and who did it",
          "under:text=/ id:int", "id, or changes and by", R"j({"under":"/nodes"})j", WatchCmd);
   }
}
