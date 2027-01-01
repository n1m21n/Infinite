#include "Patch.h"
#include "Base64.h"
#include "TileStore.h"
#include "BlendModes.h"
#include "core/Provenance.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

#include "../arrange/ArrangeModel.h"
#include "INode.h"
#include "platform/AppPaths.h"

namespace Patch
{
namespace
{
   const char* kMagic = "infinite-patch";
   const int kVersion = 1;

   std::vector<std::string> sRecents;
   const size_t kMaxRecents = 10;

   std::string RecentsPath()
   {
      std::string dir = AppPaths::SettingsDir();
      if (dir.empty())
         return std::string();
      const std::string path = dir + "/Infinite.recents";
      // See ThemePath() in CategoryColors.cpp: same one-shot migration from the
      // flat pre-AppSupportDir location, so the recent-patch list survives the
      // upgrade instead of resetting on first launch.
      const std::string home = AppPaths::HomeDir();
      if (!home.empty())
         AppPaths::MigrateLegacyFile(home + "/Library/Application Support/Infinite.recents", path);
      return path;
   }

   // Written with %.9g so a float survives the round trip exactly rather than
   // drifting a little every time a patch is opened and saved again.
   std::string FloatToString(float v)
   {
      char buf[40];
      snprintf(buf, sizeof(buf), "%.9g", (double)v);
      return buf;
   }

   // Same idea as FloatToString, one extra significant digit for a double -
   // used for GestureSample::timeSec, where operator<<'s default 6-digit
   // precision would visibly coarsen a recording's timing on every re-save.
   std::string DoubleToString(double v)
   {
      char buf[48];
      snprintf(buf, sizeof(buf), "%.17g", v);
      return buf;
   }

   // A node reference or slot: an integer, or a bare word (an `id` / slot name)
   // that PatchSchema::Resolve turns into one. A word is stored in `word` and
   // `num` is left alone.
   bool ReadRef(std::istringstream& in, int& num, std::string& word, bool& named)
   {
      std::string tok;
      if (!(in >> tok))
         return false;
      char* end = nullptr;
      const long v = std::strtol(tok.c_str(), &end, 10);
      if (end != tok.c_str() && *end == '\0')
         num = (int)v;
      else
      {
         word = tok;
         named = true;
      }
      return true;
   }

   std::string TrimRight(std::string v)
   {
      while (!v.empty() && (v.back() == ' ' || v.back() == '\t'))
         v.pop_back();
      return v;
   }

   // Same escaping as Writer::Text/Reader::Text below, factored out for the
   // "expr" record - free text on a single line, outside of any node.
   std::string EscapeLine(const std::string& value)
   {
      std::string clean;
      for (char c : value)
      {
         if (c == '\\')
            clean += "\\\\";
         else if (c == '\n')
            clean += "\\n";
         else if (c != '\r')
            clean += c;
      }
      return clean;
   }

   std::string UnescapeLine(const std::string& raw)
   {
      std::string out;
      for (size_t i = 0; i < raw.size(); i++)
      {
         if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == 'n')
         {
            out += '\n';
            i++;
         }
         else if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\')
         {
            out += '\\';
            i++;
         }
         else
         {
            out += raw[i];
         }
      }
      return out;
   }

   class Writer : public ParamVisitor
   {
   public:
      std::vector<std::pair<std::string, std::string>> out;

      void Float(const char* name, float& value) override
      {
         out.push_back({ std::string("f ") + name, FloatToString(value) });
      }
      void Int(const char* name, int& value) override
      {
         out.push_back({ std::string("i ") + name, std::to_string(value) });
      }
      void Bool(const char* name, bool& value) override
      {
         out.push_back({ std::string("b ") + name, value ? "1" : "0" });
      }
      void Text(const char* name, std::string& value) override
      {
         // A newline cannot go in raw - the format is one parameter per line,
         // so it would be read back as the start of the next parameter. It is
         // escaped rather than folded to a space because for a Comment the line
         // breaks are the content, and because this same round trip is what
         // undo/redo and copy/paste use: folding lost a comment's shape on the
         // next undo, not just on the next save. Backslash is escaped too, so
         // unescaping on load has exactly one reading.
         out.push_back({ std::string("s ") + name, EscapeLine(value) });
      }
      void Color(const char* name, float rgb[3]) override
      {
         out.push_back({ std::string("c ") + name,
                         FloatToString(rgb[0]) + " " + FloatToString(rgb[1]) + " " +
                            FloatToString(rgb[2]) });
      }
   };

   class Reader : public ParamVisitor
   {
   public:
      std::map<std::string, std::string> values;

      // Every setter leaves the field untouched when the key is absent, so a
      // patch written before a parameter existed still loads and that parameter
      // simply keeps its default.
      // A non-finite value ("nan", "inf", or a number past float range) is
      // treated like a missing key: kernels clamp with std::clamp, which
      // passes NaN straight through, and one NaN in a feedback path (Delay's
      // line) silences the whole master until the node is removed. Patch
      // load, paste, and OSC/RPC param sets all arrive here.
      // A value past what an int holds (|v| >= 2^31) is dropped the same way:
      // enums, counts and sizes are stored as floats and read back with
      // (int)v, which is undefined for those. Every other writer (sliders,
      // typed values, modulation, expressions) already clamps to the param's
      // range; only a file or remote set can carry 1e30.
      void Float(const char* name, float& value) override
      {
         auto it = values.find(std::string("f ") + name);
         if (it != values.end())
         {
            const float parsed = (float)atof(it->second.c_str());
            if (std::isfinite(parsed) && std::fabs(parsed) < 2147483648.0f)
               value = parsed;
         }
      }
      void Int(const char* name, int& value) override
      {
         auto it = values.find(std::string("i ") + name);
         if (it != values.end())
         {
            // atoi is undefined past int range; saturate instead.
            const long long parsed = strtoll(it->second.c_str(), nullptr, 10);
            value = (int)std::clamp<long long>(parsed, INT_MIN, INT_MAX);
         }
      }
      void Bool(const char* name, bool& value) override
      {
         auto it = values.find(std::string("b ") + name);
         if (it != values.end())
            value = it->second == "1";
      }
      void Text(const char* name, std::string& value) override
      {
         auto it = values.find(std::string("s ") + name);
         if (it == values.end())
            return;
         // Undoes Writer::Text. Any other escape is left exactly as written:
         // patches saved before text was escaped at all never contain "\\n" or
         // "\\\\", so they read back unchanged.
         value = UnescapeLine(it->second);
      }
      void Color(const char* name, float rgb[3]) override
      {
         auto it = values.find(std::string("c ") + name);
         if (it == values.end())
            return;
         std::istringstream in(it->second);
         float r = rgb[0], g = rgb[1], b = rgb[2];
         in >> r >> g >> b;
         rgb[0] = r; rgb[1] = g; rgb[2] = b;
      }
   };
}

std::string UnescapeText(const std::string& raw) { return UnescapeLine(raw); }

void SaveParams(INode* node, std::vector<std::pair<std::string, std::string>>& out)
{
   if (node == nullptr)
      return;
   Writer writer;
   node->VisitParams(writer);
   out = writer.out;
}

void LoadParams(INode* node, const std::vector<std::pair<std::string, std::string>>& in)
{
   if (node == nullptr)
      return;
   Reader reader;
   for (const auto& entry : in)
      reader.values[entry.first] = entry.second;
   node->VisitParams(reader);
}

int FormatVersion() { return kVersion; }

bool SavedBefore(const Data& data, const NodeRecord& rec, int rev)
{
   return rec.hasFlags && std::max(data.rev, 1) < rev;
}

static void WriteBody(std::ostream& file, const Data& data);

bool WriteText(const Data& data, std::string& out)
{
   std::ostringstream stream;
   WriteBody(stream, data);
   out = stream.str();
   return true;
}

bool Write(const std::string& path, const Data& data, std::string& outError)
{
   std::string text;
   WriteText(data, text);
   return AppPaths::WriteFileAtomic(path, text, outError);
}

static void WriteBody(std::ostream& file, const Data& data)
{
   file << kMagic << " " << kVersion << "\n";
   file << Provenance::PatchHeader(); // credit comment; the loader skips '#' lines
   // Blend modes 11..13 are the corrected Overlay/Soft Light/Hard Light; a file without this
   // line predates the fix and its clips are mapped to the (old) modes 32..34 on load.
   file << "blendfix 1\n";
   // Records read from an older file and written straight back (--canonicalize) keep its revision, so their
   // missing keys still mean what they meant; records built from live nodes carry every key.
   const bool fromOlderFile = std::any_of(data.nodes.begin(), data.nodes.end(),
                                          [&](const NodeRecord& n) { return SavedBefore(data, n); });
   file << "rev " << (fromOlderFile ? std::max(data.rev, 1) : kRevision) << "\n";
   for (const NodeRecord& node : data.nodes)
   {
      const float px = (std::isfinite(node.x) && std::abs(node.x) <= 1e6f && node.x > -2e9f) ? node.x : 0.0f;
      const float py = (std::isfinite(node.y) && std::abs(node.y) <= 1e6f && node.y > -2e9f) ? node.y : 0.0f;
      file << "node " << node.index << " " << node.category << " " << node.typeName << "\n";
      // Its own line, not an `s uid` param: FieldGraphNode already writes an
      // unrelated `s uid <hex>` param and the two would collide on load.
      if (node.uid != 0)
         file << "  uid " << node.uid << "\n";
      if (!node.id.empty())
         file << "  id " << node.id << "\n";
      file << "  pos " << FloatToString(px) << " " << FloatToString(py) << "\n";
      file << "  flags " << (node.showParams ? 1 : 0) << " " << (node.bypassed ? 1 : 0) << " "
           << (node.showMiniViewport ? 1 : 0) << " " << (node.showAdvancedParams ? 1 : 0) << "\n";
      for (const auto& p : node.params)
         file << "  " << p.first << " " << p.second << "\n";
      file << "end\n";
   }
   // srcOutput is a later addition (build step 11, §5.3 - FieldPixelNode's
   // aux texture output is the first image source with more than one image
   // output): always written now, defaults to 0 via >>'s failed-extraction
   // behaviour on any patch saved before this field existed - same pattern
   // as "note"'s srcOutput and "mod"'s lo/hi/enabled below.
   for (const CableRecord& c : data.cables)
      file << "cable " << c.dstIndex << " " << c.dstSlot << " " << c.srcIndex << " " << c.srcOutput << "\n";
   for (const CableRecord& c : data.geometry)
      file << "geo " << c.dstIndex << " " << c.dstSlot << " " << c.srcIndex << " " << c.srcOutput << "\n";
   for (const CableRecord& c : data.audio)
      file << "aud " << c.dstIndex << " " << c.dstSlot << " " << c.srcIndex << " " << c.srcOutput << "\n";
   for (const CableRecord& c : data.notes)
      file << "note " << c.dstIndex << " " << c.dstSlot << " " << c.srcIndex << " " << c.srcOutput << "\n";
   for (const ModRecord& m : data.modulation)
   {
      file << "mod " << m.dstIndex << " " << m.dstParam << " "
           << m.srcIndex << " " << m.srcOutput << " "
           << m.polarity << " " << FloatToString(m.depth) << " " << FloatToString(m.centre);
      // Only ever omitted for a binding that was loaded from a pre-lo/hi
      // patch and never actually drawn a frame before being saved again
      // (so EnsureRange never ran) - see ModRecord::hasRange. Everything
      // else always has a resolved range by the time it's saved.
      // enabled is positional and trails lo/hi, so a disabled binding that
      // hasn't resolved a range yet still needs one written to carry
      // enabled at all - force hasRange so the tokens line up.
      // smoothMs trails curve, so a smoothed binding writes curve (even 0)
      // and enabled ahead of it for the tokens to line up.
      const bool hasSmooth = m.smoothMs > 0.0f;
      const bool hasCurve = std::abs(m.curve) > 0.0001f || hasSmooth;
      const bool hasRange = m.hasRange || !m.enabled || hasCurve;
      if (hasRange)
      {
         file << " " << FloatToString(m.lo) << " " << FloatToString(m.hi);
         if (!m.enabled || hasCurve)
         {
            file << " " << (m.enabled ? "1" : "0");
            if (hasCurve)
               file << " " << FloatToString(m.curve);
            if (hasSmooth)
               file << " " << FloatToString(m.smoothMs);
         }
      }
      file << "\n";
   }
   for (const PaletteRecord& p : data.palette)
      file << "pal " << p.dstIndex << " " << p.dstColor << " "
           << p.srcIndex << " " << p.srcSwatch << "\n";
   for (const ExprRecord& e : data.expressions)
   {
      file << "expr " << e.dstIndex << " " << e.dstParam << " " << EscapeLine(e.text) << "\n";
      if (std::abs(e.curve) > 0.0001f)
         file << "exprcurve " << e.dstIndex << " " << e.dstParam << " " << FloatToString(e.curve) << "\n";
   }
   for (const GlobalRecord& g : data.globals)
      file << "glob " << g.name << " " << EscapeLine(g.expr) << "\n";
   if (data.perfLayout.cellSize != 76 || data.perfLayout.pageCount > 1 || !data.perfLayout.pageNames.empty() ||
       !data.perfLayout.pageColors.empty())
   {
      // Names go on their own `perfname` lines, one per page, rather than as
      // trailing tokens here. EscapeLine escapes backslashes and newlines but
      // NOT spaces, and every default page name has one ("Page 1", "Master
      // FX", "<name> Copy"), so the old trailing-token form split a single
      // name into several on reload. Free-form text has to be last on its own
      // line - the same rule the rest of this format already follows.
      file << "perfui " << data.perfLayout.cellSize << " " << data.perfLayout.pageCount << "\n";
      for (size_t i = 0; i < data.perfLayout.pageNames.size(); i++)
         file << "perfname " << i << " " << EscapeLine(data.perfLayout.pageNames[i]) << "\n";
      for (size_t i = 0; i < data.perfLayout.pageColors.size(); i++)
         if (data.perfLayout.pageColors[i] != 0)
         {
            char hex[16];
            std::snprintf(hex, sizeof(hex), "%06X", data.perfLayout.pageColors[i] & 0xFFFFFFu);
            file << "perfcolor " << i << " " << hex << "\n";
         }
   }
   for (const HostParamRecord& h : data.hostParams)
      file << "hostparam " << h.slot << " " << h.dstIndex << " " << h.dstParam << "\n";
   for (size_t i = 0; i < data.performance.size(); i++)
   {
      const PerfRecord& p = data.performance[i];
      std::string boolToken = p.boolName.empty() ? "-" : p.boolName;
      file << "perf " << p.kind << " " << p.dstIndex << " " << p.dstParam << " " << p.dstParam2 << " "
           << p.cellX << " " << p.cellY << " " << p.page << " "
           << FloatToString(p.colorR) << " " << FloatToString(p.colorG) << " " << FloatToString(p.colorB) << " "
           << FloatToString(p.value) << " " << FloatToString(p.value2) << " "
           << boolToken << " " << EscapeLine(p.label) << "\n";
      for (const auto& t : p.targets)
      {
         std::string bTok = t.boolName.empty() ? "-" : t.boolName;
         file << "perftarget " << i << " " << t.dstIndex << " " << t.dstParam << " 0 " << bTok << "\n";
      }
      for (const auto& t : p.targetsY)
      {
         std::string bTok = t.boolName.empty() ? "-" : t.boolName;
         file << "perftarget " << i << " " << t.dstIndex << " " << t.dstParam << " 1 " << bTok << "\n";
      }
      if (p.midiDevice != 0)
         file << "perfmidi " << i << " 0 " << p.midiDevice << " " << p.midiChannel << " " << p.midiController << " " << (p.midiIsNote ? 1 : 0) << "\n";
      if (p.midiDeviceY != 0)
         file << "perfmidi " << i << " 1 " << p.midiDeviceY << " " << p.midiChannelY << " " << p.midiControllerY << " " << (p.midiIsNoteY ? 1 : 0) << "\n";
   }
   file << "transport " << FloatToString(data.transport.bpm) << " "
        << data.transport.timeSigNum << " " << data.transport.timeSigDen << " "
        << data.transport.key << " " << data.transport.scale << "\n";
   // Only when set, so a patch without a progression saves as it did before.
   if (data.transport.chordSteps > 0)
   {
      file << "songchords " << data.transport.chordSteps;
      for (int i = 0; i < data.transport.chordSteps && i < 8; i++)
         file << " " << data.transport.chordDegree[i] << " " << data.transport.chordType[i];
      file << "\n";
   }
   for (const GestureRecord& g : data.gestures)
   {
      file << "gesture " << g.dstIndex << " " << g.dstParam << " "
           << FloatToString(g.speed) << " " << (g.hasRangeOverride ? 1 : 0) << " "
           << FloatToString(g.rangeLo) << " " << FloatToString(g.rangeHi) << " "
           << g.samples.size();
      for (const GestureSample& s : g.samples)
         file << " " << FloatToString(s.value) << " " << DoubleToString(s.timeSec) << " "
              << (s.startsNewGrab ? 1 : 0);
      file << "\n";
      if (std::abs(g.curve) > 0.0001f)
         file << "gesturecurve " << g.dstIndex << " " << g.dstParam << " " << FloatToString(g.curve) << "\n";
   }
   for (size_t i = 0; i < data.streams.size(); i++)
   {
      const StreamRecord& s = data.streams[i];
      file << "stream " << s.type << " " << s.blendMode << " " << FloatToString(s.opacity) << " "
           << FloatToString(s.gainDb) << " " << FloatToString(s.pan) << " "
           << (s.enabled ? 1 : 0) << " " << s.groupId << " " << EscapeLine(s.name) << "\n";
      // The stream's own id trails the line it has always had, so an older
      // build reading a newer patch still gets the lane (it just ignores the
      // extra token, which lands after the name and so is part of the name -
      // hence a separate line instead).
      if (s.id != 0)
         file << "streamid " << i << " " << s.id << "\n";
      // `cliptick`, not `clip`: the old tag's fields are seconds in fixed
      // positions and reinterpreting them as ticks would silently corrupt
      // every pre-tick patch. New tag, new grammar, old tag stays readable.
      for (const ClipRecord& c : s.clips)
         file << (c.sessionScene >= 0 ? "slotclip " : "cliptick ") << i << " " << c.id << " " << c.startTick << " " << c.lengthTick << " "
              << c.srcUid << " " << c.srcOutput << " " << c.fadeInTick << " " << c.fadeOutTick << " "
              << FloatToString(c.gainDb) << " " << (c.enabled ? 1 : 0) << " " << c.groupId << " "
              << FloatToString(c.colorR) << " " << FloatToString(c.colorG) << " " << FloatToString(c.colorB) << " "
              << EscapeLine(c.name) << "\n";
      // Own lines, not cliptick fields: cliptick ends in a to-end-of-line
      // name, so nothing can be appended after it.
      if (s.mute || s.solo)
         file << "streammix " << i << " " << (s.mute ? 1 : 0) << " " << (s.solo ? 1 : 0) << "\n";
      if (s.rowHeight != 0.0f)
         file << "streamrowheight " << i << " " << FloatToString(s.rowHeight) << "\n";
      if (s.colorR + s.colorG + s.colorB > 0.0f) // 0,0,0 = no colour
         file << "streamcolor " << i << " " << FloatToString(s.colorR) << " " << FloatToString(s.colorG) << " "
              << FloatToString(s.colorB) << "\n";
      for (const ClipRecord& c : s.clips)
         if (c.blendMode > 0)
            file << "clipblend " << i << " " << c.id << " " << c.blendMode << "\n";
      for (const ClipRecord& c : s.clips)
         if (c.pan != 0.0f || c.pitch != 0.0f || !c.syncToTempo)
            file << "clipaudio " << i << " " << c.id << " " << FloatToString(c.pan) << " "
                 << FloatToString(c.pitch) << " " << (c.syncToTempo ? 1 : 0) << "\n";
      for (const ClipRecord& c : s.clips)
         if (c.colorBrightness != 0.0f || c.colorContrast != 0.0f || c.colorSaturation != 1.0f)
            file << "clipgrade " << i << " " << c.id << " " << FloatToString(c.colorBrightness) << " "
                 << FloatToString(c.colorContrast) << " " << FloatToString(c.colorSaturation) << "\n";
      for (const ClipRecord& c : s.clips)
         if (c.opacity != 1.0f)
            file << "clipopacity " << i << " " << c.id << " " << FloatToString(c.opacity) << "\n";
      // Variable-length, so it runs to end of line and nothing may be
      // appended after it - see the format comment in Patch.h.
      for (const ClipRecord& c : s.clips)
         if (!c.bypassedModParams.empty())
         {
            file << "clipmodbypass " << i << " " << c.id;
            for (int paramIndex : c.bypassedModParams)
               file << " " << paramIndex;
            file << "\n";
         }
      for (const ClipRecord& c : s.clips)
         if (!c.retrigger)
            file << "clipretrigger " << i << " " << c.id << " 0\n";
      for (const ClipRecord& c : s.clips)
         if (c.sampleDropped)
            file << "clipsample " << i << " " << c.id << " 1\n";
      // BPM sync (step 3): only written for a Sample with a non-default
      // sampleBpm or a real sourceDurationSeconds, same append-only,
      // own-line convention as clipretrigger/clipsample above - an older
      // reader just skips a tag it doesn't know.
      for (const ClipRecord& c : s.clips)
         if (c.sampleDropped && (c.sampleBpm != 120.0f || c.sourceDurationSeconds != 0.0f))
            file << "clipbpm " << i << " " << c.id << " " << FloatToString(c.sampleBpm) << " "
                 << FloatToString(c.sourceDurationSeconds) << "\n";
      // Frozen native-tempo reference (see Clip::origBpm's own comment) -
      // own tag, same append-only convention, written whenever it's a real
      // captured value (not the -1 load-time sentinel) so an unsynced clip's
      // playback ratio round-trips instead of resetting to "native speed"
      // on every reload.
      for (const ClipRecord& c : s.clips)
         if (c.sampleDropped && c.origBpm > 0.0f)
            file << "cliporigbpm " << i << " " << c.id << " " << FloatToString(c.origBpm) << "\n";
      // Split-derived source offset: own tag, same append-only convention -
      // only written when non-zero (i.e. the clip is a split-off right
      // half) so an unsplit Sample's patch line stays exactly as it was.
      for (const ClipRecord& c : s.clips)
         if ((c.sampleDropped || c.reverse) && c.sourceOffsetSeconds != 0.0f)
            file << "clipsrcoffset " << i << " " << c.id << " " << FloatToString(c.sourceOffsetSeconds) << "\n";
      // Per-clip speed and direction: own tag, only written when not the
      // default, so an ordinary clip's patch is unchanged.
      for (const ClipRecord& c : s.clips)
         if (c.speed != 1.0f || c.reverse)
            file << "clipspeed " << i << " " << c.id << " " << FloatToString(c.speed) << " " << (c.reverse ? 1 : 0) << "\n";
      // Session view slots (see ClipRecord::sessionScene): which row, and the
      // slot's follow action. Own tag, written only for slot records.
      for (const ClipRecord& c : s.clips)
         if (c.sessionScene >= 0)
            file << "sessionslot " << i << " " << c.id << " " << c.sessionScene << " " << c.followAction << " "
                 << c.followBars << " " << (c.slotLoop ? 1 : 0) << " " << c.slotLoopTicks << " "
                 << c.slotQuantize << " " << c.slotLaunchMode << "\n";
      // MIDI lanes (docs/plans/piano-roll/README.md §5): link, clip content
      // window, then the notes. Own tags, so an older reader skips them.
      if (s.type == kStreamMidi)
      {
         if (s.noteNodeUid != 0 || s.scaleSnap || s.drumRows)
         {
            file << "streamnote " << i << " " << s.noteNodeUid << " " << (s.scaleSnap ? 1 : 0);
            if (s.drumRows) file << " 1";
            file << "\n";
         }
         if (s.pageOrder != 0)
            file << "streampage " << i << " " << s.pageOrder << "\n";
         for (const ClipRecord& c : s.clips)
         {
            file << "clipmidi " << i << " " << c.id << " " << c.nextNoteId << " " << c.contentOffset << " "
                 << (c.midiLoop ? 1 : 0) << " " << c.loopStart << " " << c.loopLength << " " << c.transpose << " "
                 << FloatToString(c.velScale) << " " << FloatToString(c.swing);
            if (c.chanceScale != 1.0f) file << " " << FloatToString(c.chanceScale);
            file << "\n";
            if (!c.genSpec.empty())
               file << "gen " << i << " " << c.id << " " << c.genSpec << "\n";
            for (const Arrange::Clip::GenTake& t : c.takes)
               if (t.pin)
                  file << "gentake " << i << " " << c.id << " pin=1 " << t.spec << "\n";
            for (const Arrange::Note& n : c.notes)
            {
               file << "clipnote " << i << " " << c.id << " id=" << n.id << " s=" << n.start << " l=" << n.length
                    << " p=" << (int)n.pitch;
               if (n.vel != 100) file << " v=" << (int)n.vel;
               if (n.relVel != 64) file << " r=" << (int)n.relVel;
               if (n.chance != 1.0f) file << " c=" << FloatToString(n.chance);
               if (n.mute) file << " m=1";
               if (n.gainDb != 0.0f) file << " g=" << FloatToString(n.gainDb);
               if (n.pan != 0.0f) file << " pan=" << FloatToString(n.pan);
               const char* names[3] = { "bend", "press", "timbre" };
               const std::vector<Arrange::ExprPoint>* curves[3] = { &n.bend, &n.pressure, &n.timbre };
               for (int k = 0; k < 3; k++)
                  if (!curves[k]->empty())
                  {
                     file << " " << names[k] << "=";
                     for (size_t q = 0; q < curves[k]->size(); q++)
                        file << (q ? "," : "") << (*curves[k])[q].at << ":" << FloatToString((*curves[k])[q].v);
                  }
               file << "\n";
            }
         }
      }
   }
   for (const MarkerRecord& mk : data.markers)
      file << "marker " << mk.id << " " << mk.posTick << " " << mk.color << " " << EscapeLine(mk.name) << "\n";
   // Track groups: a new tag line, one per group, same shape as `marker` -
   // an older reader that doesn't know this tag simply skips the line
   // (see the "anything else is from a newer version" catch-all below).
   // The 4th token used to be `collapsed`, now unused (nested groups never
   // collapse) - written as a literal 0 placeholder so the token positions
   // stay append-only and an older reader (which still parses that slot as
   // collapsed, harmlessly) doesn't shift. `parentGroupId` is the new 5th
   // token, added after it for the same reason.
   for (const SceneRecord& sc : data.scenes)
      file << "scene " << FloatToString(sc.tempo) << " " << EscapeLine(sc.name) << "\n";
   for (size_t k = 0; k < data.scenes.size(); k++)
      if (data.scenes[k].quantize != -1 || data.scenes[k].additive || data.scenes[k].followNext)
         file << "scenemeta " << k << " " << data.scenes[k].quantize << " " << (data.scenes[k].additive ? 1 : 0) << " "
              << (data.scenes[k].followNext ? 1 : 0) << " " << data.scenes[k].followBars << "\n";
   if (data.sessionQuantize != 2)
      file << "sessionmeta " << data.sessionQuantize << "\n";
   {
      // The Studio escapes its own text, so a line never holds a newline.
      size_t at = 0;
      while (at < data.studio.size())
      {
         const size_t nl = data.studio.find('\n', at);
         const std::string line = data.studio.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
         if (!line.empty())
            file << "studio " << line << "\n";
         at = nl == std::string::npos ? data.studio.size() : nl + 1;
      }
   }
   {
      size_t at = 0;
      while (at < data.fieldPages.size())
      {
         const size_t nl = data.fieldPages.find('\n', at);
         const std::string line = data.fieldPages.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
         if (!line.empty())
            file << "fieldpage " << line << "\n";
         at = nl == std::string::npos ? data.fieldPages.size() : nl + 1;
      }
   }
   for (const std::string& c : data.checks)
      if (c.find('\n') == std::string::npos)
         file << "check " << c << "\n";
   {
      // Painted pixels: a param that names tiles (2D View paint layers) brings them along.
      std::vector<std::string> keys;
      for (const NodeRecord& node : data.nodes)
         for (const auto& kv : node.params)
            TileStore::CollectKeys(kv.second, keys);
      for (const std::string& k : keys)
      {
         const std::vector<uint8_t> png = TileStore::Encoded(k);
         if (!png.empty())
            file << "blob " << k << " " << Base64::Encode(png.data(), png.size()) << "\n";
      }
   }
   for (const TrackGroupRecord& g : data.trackGroups)
      file << "trackgroup " << g.id << " " << g.color << " " << (g.enabled ? 1 : 0) << " "
           << (g.collapsed ? 1 : 0) << " " << g.parentGroupId << " " << EscapeLine(g.name) << "\n";
   {
      const ArrangeSettingsRecord& a = data.arrangeSettings;
      file << "arrange " << a.nextId << " " << a.timeDisplay << " " << a.snapDivision << " "
           << (a.snapTriplet ? 1 : 0) << " " << FloatToString(a.zoom) << " " << FloatToString(a.scroll) << " "
           << (a.loopEnabled ? 1 : 0) << " " << a.loopStart << " " << a.loopEnd << " " << a.dockSide << " "
           << a.renderWidth << " " << a.renderHeight << " " << a.renderFps << " " << a.renderSampleRate << " "
           << a.renderFormat << " " << a.renderRangeKind << " " << a.renderRangeStart << " "
           << a.renderRangeEnd << " " << a.renderAudioSource << " " << a.renderVideoSource << " "
           << EscapeLine(a.renderFolder) << "\n";
      // Separately-tagged, written only when non-default - same append-only
      // convention as clipretrigger/clipsample above, so an older reader
      // (which doesn't know this tag) just skips the line instead of
      // misparsing the fixed-order "arrange" line's trailing renderFolder.
      if (!a.importSyncToTempo)
         file << "arrangeimportsync 0\n";
   }
   if (data.viewport.open || !data.viewport.nodes.empty() || data.viewport.dock != 1 ||
       data.viewport.width != 320.0f || data.viewport.height != 260.0f)
   {
      file << "viewport " << (data.viewport.open ? 1 : 0) << " " << data.viewport.dock << " "
           << FloatToString(data.viewport.width) << " " << FloatToString(data.viewport.height);
      for (int nodeIdx : data.viewport.nodes)
         file << " " << nodeIdx;
      file << "\n";
   }

}

bool Read(const std::string& path, Data& outData, std::string& outError)
{
   std::ifstream file(AppPaths::FsPath(path));
   if (!file)
   {
      outError = "could not open " + path;
      return false;
   }
   return ReadStream(file, outData, outError);
}

bool ReadText(const std::string& text, Data& outData, std::string& outError)
{
   std::istringstream stream(text);
   return ReadStream(stream, outData, outError);
}

bool ReadStream(std::istream& file, Data& outData, std::string& outError)
{
   std::string line;
   if (!std::getline(file, line))
   {
      outError = "file is empty";
      return false;
   }
   // A Windows editor or an AI tool may write CRLF line ends and a UTF-8 BOM.
   // std::getline keeps the '\r', which would end up inside type names and
   // string values, and the BOM would fail the magic check.
   if (line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
       (unsigned char)line[2] == 0xBF)
      line.erase(0, 3);
   {
      std::istringstream header(line);
      std::string magic;
      int version = 0;
      header >> magic >> version;
      if (magic != kMagic)
      {
         outError = "not an Infinite patch";
         return false;
      }
      if (version > kVersion)
      {
         outError = "patch was written by a newer version of Infinite";
         return false;
      }
   }

   NodeRecord current;
   bool inNode = false;
   std::string pendingHint;

   // Legacy `clip` lines are seconds; converting them needs the file's bpm,
   // which the `transport` line may carry *after* them. So they are parked
   // here and folded in once the whole file has been read.
   struct LegacyClip
   {
      int stream = -1;
      double startSeconds = 0.0, lengthSeconds = 1.0;
      int srcIndex = -1, srcOutput = 0;
      float fadeInSec = 0.0f, fadeOutSec = 0.0f, gainDb = 0.0f;
      float colorR = 0.0f, colorG = 0.0f, colorB = 0.0f;
      std::string name;
   };
   std::vector<LegacyClip> legacyClips;
   bool sawArrangeLine = false;
   bool sawBlendFix = false;

   int lineNo = 1; // the header was line 1
   while (std::getline(file, line))
   {
      lineNo++;
      if (!line.empty() && line.back() == '\r')
         line.pop_back();
      // Leading whitespace is cosmetic in the file, so strip it before parsing.
      size_t start = line.find_first_not_of(" \t");
      if (start == std::string::npos)
         continue;
      line = line.substr(start);
      // `#` starts a comment line (hand-written patches). Never part of a
      // GUI-written file, whose free text always follows a tag.
      if (line[0] == '#')
      {
         // `# near <id>` / `# band <name>` is a layout hint for the next node
         // block (PatchLayout); any other comment is just skipped.
         if (line.compare(0, 7, "# near ") == 0 || line.compare(0, 7, "# band ") == 0)
            pendingHint = TrimRight(line.substr(2));
         continue;
      }

      std::istringstream in(line);
      std::string tag;
      in >> tag;

      if (tag == "node")
      {
         current = NodeRecord();
         current.line = lineNo;
         current.hasPos = false; // until a `pos` line says otherwise
         current.layoutHint = pendingHint;
         pendingHint.clear();
         in >> current.index >> current.category;
         std::getline(in, current.typeName);
         if (!current.typeName.empty() && current.typeName[0] == ' ')
            current.typeName.erase(0, 1);
         current.typeName = TrimRight(current.typeName);
         inNode = true;
      }
      else if (tag == "end")
      {
         if (inNode)
            outData.nodes.push_back(current);
         inNode = false;
      }
      else if (tag == "uid" && inNode)
      {
         in >> current.uid;
      }
      else if (tag == "id" && inNode)
      {
         in >> current.id;
         current.idLine = lineNo;
         outData.hasNamedRefs = true;
      }
      else if (tag == "pos" && inNode)
      {
         in >> current.x >> current.y;
         current.hasPos = true;
         if (!std::isfinite(current.x) || std::abs(current.x) > 1e6f || current.x <= -2e9f) current.x = 0.0f;
         if (!std::isfinite(current.y) || std::abs(current.y) > 1e6f || current.y <= -2e9f) current.y = 0.0f;
      }
      else if (tag == "flags" && inNode)
      {
         // advanced defaults to 0 (via >>'s C++11 failed-extraction behaviour)
         // when reading a patch written before showAdvancedParams existed -
         // `in` is a fresh istringstream over just this line (see the
         // getline loop above), so a missing 4th token cannot corrupt any
         // later line's parsing the way it would on a shared whole-file stream.
         int show = 0, bypass = 0, miniViewport = 0, advanced = 0;
         in >> show >> bypass >> miniViewport >> advanced;
         current.showParams = show != 0;
         current.bypassed = bypass != 0;
         current.showMiniViewport = miniViewport != 0;
         current.showAdvancedParams = advanced != 0;
         current.hasFlags = true;
      }
      else if (inNode && (tag == "f" || tag == "i" || tag == "b" || tag == "c" || tag == "s"))
      {
         std::string name;
         in >> name;
         std::string value;
         std::getline(in, value);
         if (!value.empty() && value[0] == ' ')
            value.erase(0, 1);
         if (tag != "s")
            value = TrimRight(value); // numbers only; text keeps its own spaces
         if (tag == "i")
         {
            char* end = nullptr;
            std::strtod(value.c_str(), &end);
            if (!value.empty() && (end == value.c_str() || *end != '\0'))
               outData.hasKeyRefs = true; // a dropdown option name
         }
         current.params.push_back({ tag + " " + name, value });
         current.paramLines.push_back(lineNo);
      }
      else if (tag == "cable" || tag == "geo")
      {
         CableRecord c;
         c.line = lineNo;
         ReadRef(in, c.dstIndex, c.dstRef, outData.hasNamedRefs) && ReadRef(in, c.dstSlot, c.slotRef, outData.hasNamedRefs) &&
            ReadRef(in, c.srcIndex, c.srcRef, outData.hasNamedRefs);
         // srcOutput is a later addition (build step 11, §5.3); missing on
         // older patches, where >>'s failed-extraction behaviour leaves it
         // at its default of 0 - every pre-step-11 image cable and every
         // geometry-slot binding only ever had output 0 anyway. A
         // modulator-input-slot binding (also stored as "geo" - see
         // ConnectGeometrySlot) with a non-zero source output on an old
         // patch predates this field entirely and was already being
         // silently truncated to output 0 on every prior save, so this is
         // strictly a fix, not a new regression.
         ReadRef(in, c.srcOutput, c.outRef, outData.hasNamedRefs);
         if (tag == "cable")
            outData.cables.push_back(c);
         else
            outData.geometry.push_back(c);
      }
      else if (tag == "aud" || tag == "note")
      {
         CableRecord c;
         c.line = lineNo;
         ReadRef(in, c.dstIndex, c.dstRef, outData.hasNamedRefs) && ReadRef(in, c.dstSlot, c.slotRef, outData.hasNamedRefs) &&
            ReadRef(in, c.srcIndex, c.srcRef, outData.hasNamedRefs);
         // srcOutput is a later addition (Note Router, then audio on a later pin: Video Source,
         // Brain Source); missing on older patches, where >>'s failed-extraction behaviour leaves it 0.
         ReadRef(in, c.srcOutput, c.outRef, outData.hasNamedRefs);
         if (tag == "aud")
            outData.audio.push_back(c);
         else
            outData.notes.push_back(c);
      }
      else if (tag == "mod")
      {
         // polarity/depth/centre are a later addition; missing on older
         // patches, where >>'s failed-extraction behaviour leaves these
         // initialised values in place - see the "flags" precedent above.
         ModRecord m;
         m.line = lineNo;
         m.polarity = 0;
         m.depth = 1.0f;
         m.centre = 0.0f;
         if (ReadRef(in, m.dstIndex, m.dstRef, outData.hasNamedRefs) &&
             ReadRef(in, m.dstParam, m.dstKey, outData.hasKeyRefs) &&
             ReadRef(in, m.srcIndex, m.srcRef, outData.hasNamedRefs) &&
             ReadRef(in, m.srcOutput, m.outRef, outData.hasNamedRefs))
            in >> m.polarity >> m.depth >> m.centre;
         // lo/hi are a later addition still; missing on any patch saved
         // before they existed (or a legacy binding this session never
         // resolved a range for - see the write site), where >>'s
         // failed-extraction behaviour leaves them at 0/0 and hasRange
         // false - the field comment on ModRecord::hasRange covers what
         // happens next (lazy derivation from polarity/depth/centre).
         m.hasRange = static_cast<bool>(in >> m.lo >> m.hi);
         // enabled trails lo/hi and is only ever written alongside them;
         // missing (any older patch, or a patch saved before this field
         // existed) leaves it at its default of true.
         int enabled = 1;
         m.enabled = !(in >> enabled) || enabled != 0;
         float curve = 0.0f;
         if (in >> curve)
            m.curve = curve;
         float smoothMs = 0.0f;
         if (in >> smoothMs)
            m.smoothMs = std::max(0.0f, smoothMs);
         outData.modulation.push_back(m);
      }
      else if (tag == "pal")
      {
         PaletteRecord p;
         if (ReadRef(in, p.dstIndex, p.dstRef, outData.hasNamedRefs) && (in >> p.dstColor) &&
             ReadRef(in, p.srcIndex, p.srcRef, outData.hasNamedRefs))
            in >> p.srcSwatch;
         outData.palette.push_back(p);
      }
      else if (tag == "expr")
      {
         ExprRecord e;
         e.line = lineNo;
         if (ReadRef(in, e.dstIndex, e.dstRef, outData.hasNamedRefs))
            ReadRef(in, e.dstParam, e.dstKey, outData.hasKeyRefs);
         std::string raw;
         std::getline(in, raw);
         if (!raw.empty() && raw[0] == ' ')
            raw.erase(0, 1);
         e.text = UnescapeLine(raw);
         outData.expressions.push_back(e);
      }
      else if (tag == "exprcurve")
      {
         int dstIndex = 0, dstParam = 0;
         float curve = 0.0f;
         if (in >> dstIndex >> dstParam >> curve)
         {
            for (ExprRecord& e : outData.expressions)
            {
               if (e.dstIndex == dstIndex && e.dstParam == dstParam)
               {
                  e.curve = curve;
                  break;
               }
            }
         }
      }
      else if (tag == "glob")
      {
         GlobalRecord g;
         g.line = lineNo;
         in >> g.name;
         std::string raw;
         std::getline(in, raw);
         if (!raw.empty() && raw[0] == ' ')
            raw.erase(0, 1);
         g.expr = UnescapeLine(raw);
         if (!g.name.empty())
            outData.globals.push_back(g);
      }
      else if (tag == "perfui")
      {
         in >> outData.perfLayout.cellSize >> outData.perfLayout.pageCount;
         // Legacy (pre-`perfname`) form: names as trailing whitespace-
         // separated tokens. Still read so older patches keep whatever names
         // survived that encoding; anything written since is a perfname line.
         std::string nameToken;
         while (in >> nameToken)
            outData.perfLayout.pageNames.push_back(UnescapeLine(nameToken));
      }
      else if (tag == "perfcolor")
      {
         int page = -1;
         std::string hex;
         if (in >> page >> hex && page >= 0 && page < 1024)
         {
            if ((int)outData.perfLayout.pageColors.size() <= page)
               outData.perfLayout.pageColors.resize(page + 1, 0u);
            outData.perfLayout.pageColors[page] = (unsigned int)(std::strtoul(hex.c_str(), nullptr, 16) & 0xFFFFFFu);
         }
      }
      else if (tag == "perfname")
      {
         int page = -1;
         if (in >> page && page >= 0 && page < 1024)
         {
            std::string raw;
            std::getline(in, raw);
            if (!raw.empty() && raw[0] == ' ')
               raw.erase(0, 1);
            if ((int)outData.perfLayout.pageNames.size() <= page)
               outData.perfLayout.pageNames.resize(page + 1);
            outData.perfLayout.pageNames[page] = UnescapeLine(raw);
         }
      }
      else if (tag == "transport")
      {
         // Any missing trailing token (an older patch saved before this line
         // existed at all won't have the tag; a patch saved between adding
         // bpm/timesig and adding key/scale would be missing just those)
         // leaves the field at TransportRecord's own default via >>'s
         // failed-extraction behaviour, same precedent as "flags"/"mod" above.
         in >> outData.transport.bpm >> outData.transport.timeSigNum >> outData.transport.timeSigDen
            >> outData.transport.key >> outData.transport.scale;
      }
      else if (tag == "songchords")
      {
         int steps = 0;
         in >> steps;
         steps = std::clamp(steps, 0, 8);
         for (int i = 0; i < steps; i++)
         {
            int degree = 0, type = 0;
            if (!(in >> degree >> type))
               steps = i;
            else
            {
               outData.transport.chordDegree[i] = std::clamp(degree, -1, 11);
               outData.transport.chordType[i] = std::clamp(type, 0, 15);
            }
         }
         outData.transport.chordSteps = steps;
      }
      else if (tag == "gesture")
      {
         GestureRecord g;
         int hasRange = 0;
         size_t count = 0;
         in >> g.dstIndex >> g.dstParam >> g.speed >> hasRange >> g.rangeLo >> g.rangeHi >> count;
         g.hasRangeOverride = hasRange != 0;
         // Stop as soon as a token fails to parse (a line truncated by manual
         // editing, say) rather than looping count times regardless - matches
         // the format's general "degrade gracefully" stance rather than
         // reading garbage into later samples.
         for (size_t i = 0; i < count && in; i++)
         {
            GestureSample s;
            int newGrab = 0;
            in >> s.value >> s.timeSec >> newGrab;
            if (!in)
               break;
            s.startsNewGrab = newGrab != 0;
            g.samples.push_back(s);
         }
         // Mirrors GestureRecorder::FinalizeSession/SetPlayback: a trace with
         // fewer than two samples has no movement to replay, so it is not a
         // playback loop and is dropped rather than kept as a no-op record.
         if (g.samples.size() >= 2)
            outData.gestures.push_back(std::move(g));
      }
      else if (tag == "gesturecurve")
      {
         int dstIndex = 0, dstParam = 0;
         float curve = 0.0f;
         if (in >> dstIndex >> dstParam >> curve)
         {
            for (GestureRecord& g : outData.gestures)
            {
               if (g.dstIndex == dstIndex && g.dstParam == dstParam)
               {
                  g.curve = curve;
                  break;
               }
            }
         }
      }
      else if (tag == "hostparam")
      {
         HostParamRecord h;
         if (in >> h.slot >> h.dstIndex >> h.dstParam)
            outData.hostParams.push_back(h);
      }
      else if (tag == "perf")
      {
         PerfRecord p;
         in >> p.kind >> p.dstIndex >> p.dstParam >> p.dstParam2
            >> p.cellX >> p.cellY >> p.page
            >> p.colorR >> p.colorG >> p.colorB;
         std::string tok1;
         if (in >> tok1)
         {
            char* endP = nullptr;
            float val1 = std::strtof(tok1.c_str(), &endP);
            if (endP != tok1.c_str() && *endP == '\0')
            {
               if (std::isfinite(val1))
                  p.value = val1;
               std::string tok2;
               if (in >> tok2)
               {
                  float val2 = std::strtof(tok2.c_str(), &endP);
                  if (endP != tok2.c_str() && *endP == '\0')
                  {
                     if (std::isfinite(val2))
                        p.value2 = val2;
                     in >> p.boolName;
                  }
                  else
                  {
                     p.boolName = tok2;
                  }
               }
            }
            else
            {
               p.boolName = tok1;
            }
         }
         if (p.boolName == "-")
            p.boolName.clear();
         std::string raw;
         std::getline(in, raw);
         if (!raw.empty() && raw[0] == ' ')
            raw.erase(0, 1);
         p.label = UnescapeLine(raw);
         outData.performance.push_back(p);
      }
      else if (tag == "perftarget")
      {
         int elemIdx = 0, dstIdx = -1, dstP = -1, axis = 0;
         std::string bTok;
         if (in >> elemIdx >> dstIdx >> dstP >> axis >> bTok)
         {
            if (elemIdx >= 0 && elemIdx < (int)outData.performance.size())
            {
               PerfTarget pt;
               pt.dstIndex = dstIdx;
               pt.dstParam = dstP;
               if (bTok != "-") pt.boolName = bTok;
               if (axis == 1)
                  outData.performance[elemIdx].targetsY.push_back(pt);
               else
                  outData.performance[elemIdx].targets.push_back(pt);
            }
         }
      }
      else if (tag == "perfmidi")
      {
         int elemIdx = 0, axis = 0, dev = 0, ch = -1, ctrl = -1, isNoteInt = 0;
         if (in >> elemIdx >> axis >> dev >> ch >> ctrl >> isNoteInt)
         {
            if (elemIdx >= 0 && elemIdx < (int)outData.performance.size())
            {
               if (axis == 1)
               {
                  outData.performance[elemIdx].midiDeviceY = dev;
                  outData.performance[elemIdx].midiChannelY = ch;
                  outData.performance[elemIdx].midiControllerY = ctrl;
                  outData.performance[elemIdx].midiIsNoteY = (isNoteInt != 0);
               }
               else
               {
                  outData.performance[elemIdx].midiDevice = dev;
                  outData.performance[elemIdx].midiChannel = ch;
                  outData.performance[elemIdx].midiController = ctrl;
                  outData.performance[elemIdx].midiIsNote = (isNoteInt != 0);
               }
            }
         }
      }
      else if (tag == "stream")
      {
         // Always pushed, even when malformed: a clip line refers to its
         // stream by position, so dropping one would shift every later clip
         // onto the wrong lane. Missing/garbage tokens leave defaults.
         StreamRecord s;
         in >> s.type >> s.blendMode >> s.opacity >> s.gainDb >> s.pan;
         // Trailing fields: a pre-groups patch's `stream` line has no more
         // numeric tokens here (next thing on the line is the escaped name),
         // so this extraction fails. Per C++11 that ZEROES the target on
         // failure - so `enabled` would land on false/disabled unless
         // explicitly restored to true here. groupId's zero-on-failure IS
         // the right default (0 = ungrouped), so it needs no such fixup.
         int enabled = 1;
         if (!(in >> enabled)) enabled = 1;
         in >> s.groupId;
         s.enabled = enabled != 0;
         std::string raw;
         std::getline(in, raw);
         if (!raw.empty() && raw[0] == ' ')
            raw.erase(0, 1);
         s.name = UnescapeLine(raw);
         if (s.type != kStreamVideo && s.type != kStreamAudio && s.type != kStreamMidi) s.type = kStreamVideo;
         if (s.blendMode < 0 || s.blendMode > 34) s.blendMode = 0;
         if (!std::isfinite(s.opacity)) s.opacity = 1.0f;
         s.opacity = std::clamp(s.opacity, 0.0f, 1.0f);
         if (!std::isfinite(s.gainDb)) s.gainDb = 0.0f;
         s.gainDb = std::clamp(s.gainDb, -60.0f, 12.0f); // the lane fader's range; 10^(dB/20) is inf past ~770 dB
         if (!std::isfinite(s.pan)) s.pan = 0.0f;
         s.pan = std::clamp(s.pan, -1.0f, 1.0f);
         outData.streams.push_back(std::move(s));
      }
      else if (tag == "streamid")
      {
         int streamIdx = -1;
         uint64_t id = 0;
         if (in >> streamIdx >> id && streamIdx >= 0 && streamIdx < (int)outData.streams.size())
            outData.streams[streamIdx].id = id;
      }
      else if (tag == "streammix")
      {
         int streamIdx = -1, mute = 0, solo = 0;
         if (in >> streamIdx >> mute >> solo && streamIdx >= 0 && streamIdx < (int)outData.streams.size())
         {
            outData.streams[streamIdx].mute = mute != 0;
            outData.streams[streamIdx].solo = solo != 0;
         }
      }
      else if (tag == "streamrowheight")
      {
         int streamIdx = -1;
         float rowHeight = 0.0f;
         if (in >> streamIdx >> rowHeight && streamIdx >= 0 && streamIdx < (int)outData.streams.size() &&
             std::isfinite(rowHeight))
            outData.streams[streamIdx].rowHeight = rowHeight;
      }
      else if (tag == "streamcolor")
      {
         int streamIdx = -1;
         float r = 0.0f, g = 0.0f, b = 0.0f;
         if (in >> streamIdx >> r >> g >> b && streamIdx >= 0 && streamIdx < (int)outData.streams.size() &&
             std::isfinite(r) && std::isfinite(g) && std::isfinite(b))
         {
            StreamRecord& st = outData.streams[streamIdx];
            st.colorR = std::clamp(r, 0.0f, 1.0f);
            st.colorG = std::clamp(g, 0.0f, 1.0f);
            st.colorB = std::clamp(b, 0.0f, 1.0f);
         }
      }
      else if (tag == "blendfix")
         sawBlendFix = true;
      else if (tag == "rev")
         in >> outData.rev;
      else if (tag == "clipblend")
      {
         int streamIdx = -1, mode = 0;
         uint64_t clipId = 0;
         if (in >> streamIdx >> clipId >> mode && streamIdx >= 0 && streamIdx < (int)outData.streams.size() &&
             clipId != 0)
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
                  c.blendMode = (mode >= 0 && mode <= 34) ? mode : 0;
      }
      else if (tag == "clipaudio")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float pan = 0.0f, pitch = 0.0f;
         int syncToTempo = 1;
         if (in >> streamIdx >> clipId >> pan >> pitch >> syncToTempo &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(pan)) pan = 0.0f;
            if (!std::isfinite(pitch)) pitch = 0.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
               {
                  c.pan = std::clamp(pan, -1.0f, 1.0f);
                  c.pitch = std::clamp(pitch, -24.0f, 24.0f);
                  c.syncToTempo = syncToTempo != 0;
               }
         }
      }
      else if (tag == "clipgrade")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float brightness = 0.0f, contrast = 0.0f, saturation = 1.0f;
         if (in >> streamIdx >> clipId >> brightness >> contrast >> saturation &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(brightness)) brightness = 0.0f;
            if (!std::isfinite(contrast)) contrast = 0.0f;
            if (!std::isfinite(saturation)) saturation = 1.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
               {
                  c.colorBrightness = std::clamp(brightness, -1.0f, 1.0f);
                  c.colorContrast = std::clamp(contrast, -1.0f, 1.0f);
                  c.colorSaturation = std::clamp(saturation, 0.0f, 2.0f);
               }
         }
      }
      else if (tag == "clipmodbypass")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         if (in >> streamIdx >> clipId && streamIdx >= 0 &&
             streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            // Read to end of line. A negative index is not a param index
            // Modulation could ever have bound, so drop it rather than
            // carrying a value no lookup can match.
            std::vector<int> params;
            for (int paramIndex = 0; in >> paramIndex; )
               if (paramIndex >= 0)
                  params.push_back(paramIndex);
            std::sort(params.begin(), params.end());
            params.erase(std::unique(params.begin(), params.end()), params.end());
            if (!params.empty())
               for (ClipRecord& c : outData.streams[streamIdx].clips)
                  if (c.id == clipId)
                     c.bypassedModParams = params;
         }
      }
      else if (tag == "clipopacity")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float opacity = 1.0f;
         if (in >> streamIdx >> clipId >> opacity &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(opacity)) opacity = 1.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
                  c.opacity = std::clamp(opacity, 0.0f, 1.0f);
         }
      }
      else if (tag == "clipretrigger")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         int retriggerVal = 1;
         if (in >> streamIdx >> clipId >> retriggerVal &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
               {
                  c.retrigger = (retriggerVal != 0);
               }
         }
      }
      else if (tag == "clipsample")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         int sampleVal = 0;
         if (in >> streamIdx >> clipId >> sampleVal &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
                  c.sampleDropped = (sampleVal != 0);
         }
      }
      else if (tag == "clipbpm")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float sampleBpm = 120.0f, sourceDurationSeconds = 0.0f;
         if (in >> streamIdx >> clipId >> sampleBpm >> sourceDurationSeconds &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(sampleBpm) || sampleBpm <= 0.0f) sampleBpm = 120.0f;
            if (!std::isfinite(sourceDurationSeconds) || sourceDurationSeconds < 0.0f) sourceDurationSeconds = 0.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
               {
                  c.sampleBpm = sampleBpm;
                  c.sourceDurationSeconds = sourceDurationSeconds;
               }
         }
      }
      else if (tag == "cliporigbpm")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float origBpm = -1.0f;
         if (in >> streamIdx >> clipId >> origBpm &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(origBpm) || origBpm <= 0.0f) origBpm = -1.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
                  c.origBpm = origBpm;
         }
      }
      else if (tag == "clipsrcoffset")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float sourceOffsetSeconds = 0.0f;
         if (in >> streamIdx >> clipId >> sourceOffsetSeconds &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(sourceOffsetSeconds) || sourceOffsetSeconds < 0.0f) sourceOffsetSeconds = 0.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
                  c.sourceOffsetSeconds = sourceOffsetSeconds;
         }
      }
      else if (tag == "clipspeed")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         float speed = 1.0f;
         int reverse = 0;
         if (in >> streamIdx >> clipId >> speed >> reverse &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0)
         {
            if (!std::isfinite(speed) || speed < 0.1f || speed > 8.0f) speed = 1.0f;
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId)
               {
                  c.speed = speed;
                  c.reverse = reverse != 0;
               }
         }
      }
      else if (tag == "streampage")
      {
         int streamIdx = -1, order = 0;
         if (in >> streamIdx >> order && streamIdx >= 0 && streamIdx < (int)outData.streams.size())
            outData.streams[streamIdx].pageOrder = order;
      }
      else if (tag == "streamnote")
      {
         int streamIdx = -1, snap = 0, drums = 0;
         uint64_t uid = 0;
         if (in >> streamIdx >> uid >> snap && streamIdx >= 0 && streamIdx < (int)outData.streams.size())
         {
            outData.streams[streamIdx].noteNodeUid = uid;
            outData.streams[streamIdx].scaleSnap = snap != 0;
            if (in >> drums)
               outData.streams[streamIdx].drumRows = drums != 0;
         }
      }
      else if (tag == "clipmidi" || tag == "clipnote" || tag == "gen" || tag == "gentake")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         if (!(in >> streamIdx >> clipId) || streamIdx < 0 || streamIdx >= (int)outData.streams.size() || clipId == 0)
            continue;
         // Notes arrive in long runs for one clip: remember the last match.
         static thread_local size_t sLastClip = 0;
         std::vector<ClipRecord>& clips = outData.streams[streamIdx].clips;
         ClipRecord* c = nullptr;
         if (sLastClip < clips.size() && clips[sLastClip].id == clipId)
            c = &clips[sLastClip];
         else
            for (size_t k = 0; k < clips.size(); k++)
               if (clips[k].id == clipId) { c = &clips[k]; sLastClip = k; break; }
         if (c == nullptr)
            continue;
         if (tag == "gen" || tag == "gentake")
         {
            std::string rest;
            std::getline(in >> std::ws, rest);
            if (tag == "gen")
               c->genSpec = rest;
            else if (rest.rfind("pin=1 ", 0) == 0)
               c->takes.push_back({ rest.substr(6), true });
         }
         else if (tag == "clipmidi")
         {
            int loop = 0;
            if (in >> c->nextNoteId >> c->contentOffset >> loop >> c->loopStart >> c->loopLength >> c->transpose
                   >> c->velScale >> c->swing)
               c->midiLoop = loop != 0;
            // Ranges are the model's business: Normalize clamps on apply.
            if (!std::isfinite(c->velScale)) c->velScale = 1.0f;
            if (!std::isfinite(c->swing)) c->swing = 0.0f;
            float chanceScale = 1.0f;
            if (in >> chanceScale && std::isfinite(chanceScale))
               c->chanceScale = chanceScale;
         }
         else
         {
            // Named fields (Patch.h): anything missing keeps the Note default.
            Arrange::Note n;
            std::string field;
            auto curve = [](const std::string& text, std::vector<Arrange::ExprPoint>& out) {
               out.clear();
               std::istringstream cs(text);
               std::string pair;
               while (std::getline(cs, pair, ',') && out.size() < 4096)
               {
                  const size_t colon = pair.find(':');
                  if (colon == std::string::npos)
                     continue;
                  Arrange::ExprPoint p;
                  p.at = std::strtoll(pair.c_str(), nullptr, 10);
                  p.v = std::strtof(pair.c_str() + colon + 1, nullptr);
                  if (std::isfinite(p.v))
                     out.push_back(p);
               }
            };
            while (in >> field)
            {
               const size_t eq = field.find('=');
               if (eq == std::string::npos)
                  continue;
               const std::string key = field.substr(0, eq);
               const std::string val = field.substr(eq + 1);
               const char* v = val.c_str();
               if (key == "id") n.id = (uint32_t)std::strtoul(v, nullptr, 10);
               else if (key == "s") n.start = std::strtoll(v, nullptr, 10);
               else if (key == "l") n.length = std::strtoll(v, nullptr, 10);
               else if (key == "p") n.pitch = (uint8_t)std::clamp((int)std::strtol(v, nullptr, 10), 0, 127);
               else if (key == "v") n.vel = (uint8_t)std::clamp((int)std::strtol(v, nullptr, 10), 1, 127);
               else if (key == "r") n.relVel = (uint8_t)std::clamp((int)std::strtol(v, nullptr, 10), 0, 127);
               else if (key == "c") n.chance = std::strtof(v, nullptr);
               else if (key == "m") n.mute = std::strtol(v, nullptr, 10) != 0;
               else if (key == "g") n.gainDb = std::strtof(v, nullptr);
               else if (key == "pan") n.pan = std::strtof(v, nullptr);
               else if (key == "bend") curve(val, n.bend);
               else if (key == "press") curve(val, n.pressure);
               else if (key == "timbre") curve(val, n.timbre);
            }
            if (!std::isfinite(n.chance)) n.chance = 1.0f;
            if (!std::isfinite(n.gainDb)) n.gainDb = 0.0f;
            if (!std::isfinite(n.pan)) n.pan = 0.0f;
            if (c->notes.size() < (size_t)Arrange::kMaxNotesPerLane)
               c->notes.push_back(std::move(n));
         }
      }
      else if (tag == "sessionslot")
      {
         int streamIdx = -1;
         uint64_t clipId = 0;
         int scene = -1, follow = 0, bars = 4;
         if (in >> streamIdx >> clipId >> scene >> follow >> bars &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() && clipId != 0 && scene >= 0 && scene < 4096)
         {
            for (ClipRecord& c : outData.streams[streamIdx].clips)
               if (c.id == clipId && c.sessionScene >= 0)
               {
                  c.sessionScene = scene;
                  c.followAction = std::clamp(follow, 0, 4);
                  c.followBars = std::clamp(bars, 1, 64);
                  int lp = 1, lt = 0, q = -1, lm = 0;   // later versions append these
                  if (in >> lp >> lt >> q >> lm)
                  {
                     c.slotLoop = lp != 0;
                     c.slotLoopTicks = std::clamp(lt, 0, 1 << 30);
                     c.slotQuantize = std::clamp(q, -1, 3);
                     c.slotLaunchMode = lm == 1 ? 1 : 0;   // the old Toggle (2) is now how every clip behaves
                  }
               }
         }
      }
      else if (tag == "scenemeta")
      {
         size_t idx = 0;
         int q = -1, add = 0;
         if (in >> idx >> q >> add && idx < outData.scenes.size())
         {
            outData.scenes[idx].quantize = std::clamp(q, -1, 3);
            outData.scenes[idx].additive = add != 0;
            int fn = 0, fb = 0;   // later versions append these
            if (in >> fn >> fb)
            {
               outData.scenes[idx].followNext = fn != 0;
               outData.scenes[idx].followBars = std::clamp(fb, 0, 64);
            }
         }
      }
      else if (tag == "blob")
      {
         std::string key, body;
         in >> key >> body;
         std::vector<uint8_t> png;
         if (Base64::Decode(body, png))
            TileStore::PutEncoded(key, std::move(png));
      }
      else if (tag == "studio")
      {
         std::string rest;
         std::getline(in, rest);
         if (!rest.empty() && rest[0] == ' ')
            rest.erase(0, 1);
         outData.studio += rest + "\n";
      }
      else if (tag == "check")
      {
         std::string rest;
         std::getline(in, rest);
         if (const size_t from = rest.find_first_not_of(' '); from != std::string::npos)
            outData.checks.push_back(rest.substr(from));
      }
      else if (tag == "fieldpage")
      {
         std::string rest;
         std::getline(in, rest);
         if (!rest.empty() && rest[0] == ' ')
            rest.erase(0, 1);
         outData.fieldPages += rest + "\n";
      }
      else if (tag == "sessionmeta")
      {
         int q = 2;
         if (in >> q)
            outData.sessionQuantize = std::clamp(q, 0, 3);
      }
      else if (tag == "scene")
      {
         SceneRecord sc;
         if (in >> sc.tempo)
         {
            if (!std::isfinite(sc.tempo) || sc.tempo < 0.0f || sc.tempo > 999.0f) sc.tempo = 0.0f;
            std::string raw;
            std::getline(in, raw);
            if (!raw.empty() && raw[0] == ' ')
               raw.erase(0, 1);
            sc.name = UnescapeLine(raw);
            outData.scenes.push_back(sc);
         }
      }
      else if (tag == "cliptick" || tag == "slotclip")
      {
         int streamIdx = -1;
         ClipRecord c;
         int enabled = 1;
         if (in >> streamIdx >> c.id >> c.startTick >> c.lengthTick >> c.srcUid &&
             streamIdx >= 0 && streamIdx < (int)outData.streams.size() &&
             c.startTick >= 0 && c.lengthTick > 0)
         {
            // Trailing settings: a missing token keeps ClipRecord's default
            // (C++11 failed-extraction), a garbage one reads as 0, so each is
            // sanitized below. Same forward-compat pattern as `cable`.
            in >> c.srcOutput >> c.fadeInTick >> c.fadeOutTick >> c.gainDb >> enabled >> c.groupId;
            c.enabled = enabled != 0;
            if (c.srcOutput < 0) c.srcOutput = 0;
            if (c.fadeInTick < 0) c.fadeInTick = 0;
            if (c.fadeOutTick < 0) c.fadeOutTick = 0;
            if (c.fadeInTick > c.lengthTick) c.fadeInTick = c.lengthTick;
            if (c.fadeOutTick > c.lengthTick) c.fadeOutTick = c.lengthTick;
            if (!std::isfinite(c.gainDb)) c.gainDb = 0.0f;
            c.gainDb = std::clamp(c.gainDb, -60.0f, 12.0f); // the clip gain slider's range
            if (in >> c.colorR >> c.colorG >> c.colorB) {}
            if (!std::isfinite(c.colorR)) c.colorR = 0.0f;
            if (!std::isfinite(c.colorG)) c.colorG = 0.0f;
            if (!std::isfinite(c.colorB)) c.colorB = 0.0f;
            c.colorR = std::clamp(c.colorR, 0.0f, 1.0f);
            c.colorG = std::clamp(c.colorG, 0.0f, 1.0f);
            c.colorB = std::clamp(c.colorB, 0.0f, 1.0f);
            std::string rawName;
            std::getline(in, rawName);
            if (!rawName.empty() && rawName[0] == ' ')
               rawName.erase(0, 1);
            c.name = UnescapeLine(rawName);
            if (tag == "slotclip")
               c.sessionScene = 0; // the row arrives on the `sessionslot` line
            outData.streams[streamIdx].clips.push_back(c);
         }
      }
      else if (tag == "clip")
      {
         // LEGACY seconds form. Parked, not stored: see legacyClips above.
         LegacyClip lc;
         int triggerMode = 0, loop = 0;
         float speed = 1.0f;
         if (in >> lc.stream >> lc.startSeconds >> lc.lengthSeconds >> lc.srcIndex &&
             lc.stream >= 0 && lc.stream < (int)outData.streams.size() &&
             std::isfinite(lc.startSeconds) && std::isfinite(lc.lengthSeconds) &&
             lc.startSeconds >= 0.0 && lc.lengthSeconds > 0.0)
         {
            // triggerMode/speed/loop are read and dropped - the engine never
            // used them (overhaul WP1). Phase 6 re-adds its own field when
            // retrigger is actually built.
            in >> lc.srcOutput >> triggerMode >> lc.fadeInSec >> lc.fadeOutSec >> lc.gainDb >> speed >> loop;
            if (lc.srcOutput < 0) lc.srcOutput = 0;
            const float len = (float)lc.lengthSeconds;
            if (!std::isfinite(lc.fadeInSec)) lc.fadeInSec = 0.0f;
            if (!std::isfinite(lc.fadeOutSec)) lc.fadeOutSec = 0.0f;
            lc.fadeInSec = std::clamp(lc.fadeInSec, 0.0f, len);
            lc.fadeOutSec = std::clamp(lc.fadeOutSec, 0.0f, len);
            if (!std::isfinite(lc.gainDb)) lc.gainDb = 0.0f;
            lc.gainDb = std::clamp(lc.gainDb, -60.0f, 12.0f);
            if (in >> lc.colorR >> lc.colorG >> lc.colorB) {}
            if (!std::isfinite(lc.colorR)) lc.colorR = 0.0f;
            if (!std::isfinite(lc.colorG)) lc.colorG = 0.0f;
            if (!std::isfinite(lc.colorB)) lc.colorB = 0.0f;
            lc.colorR = std::clamp(lc.colorR, 0.0f, 1.0f);
            lc.colorG = std::clamp(lc.colorG, 0.0f, 1.0f);
            lc.colorB = std::clamp(lc.colorB, 0.0f, 1.0f);
            std::string rawName;
            std::getline(in, rawName);
            if (!rawName.empty() && rawName[0] == ' ')
               rawName.erase(0, 1);
            lc.name = UnescapeLine(rawName);
            legacyClips.push_back(lc);
         }
      }
      else if (tag == "marker")
      {
         MarkerRecord mk;
         if (in >> mk.id >> mk.posTick >> mk.color && mk.posTick >= 0)
         {
            std::string raw;
            std::getline(in, raw);
            if (!raw.empty() && raw[0] == ' ')
               raw.erase(0, 1);
            mk.name = UnescapeLine(raw);
            outData.markers.push_back(mk);
         }
      }
      else if (tag == "trackgroup")
      {
         TrackGroupRecord g;
         int enabled = 1;
         if (in >> g.id >> g.color >> enabled && g.id != 0)
         {
            g.enabled = enabled != 0;
            int collapsed = 0;
            in >> collapsed;
            g.collapsed = (collapsed != 0);
            in >> g.parentGroupId;
            std::string raw;
            std::getline(in, raw);
            if (!raw.empty() && raw[0] == ' ')
               raw.erase(0, 1);
            g.name = UnescapeLine(raw);
            outData.trackGroups.push_back(g);
         }
      }
      else if (tag == "arrange")
      {
         ArrangeSettingsRecord& a = outData.arrangeSettings;
         int triplet = 0, loopOn = 0;
         in >> a.nextId >> a.timeDisplay >> a.snapDivision >> triplet >> a.zoom >> a.scroll
            >> loopOn >> a.loopStart >> a.loopEnd >> a.dockSide
            >> a.renderWidth >> a.renderHeight >> a.renderFps >> a.renderSampleRate
            >> a.renderFormat >> a.renderRangeKind >> a.renderRangeStart >> a.renderRangeEnd
            >> a.renderAudioSource >> a.renderVideoSource;
         a.snapTriplet = triplet != 0;
         a.loopEnabled = loopOn != 0;
         std::string raw;
         std::getline(in, raw);
         if (!raw.empty() && raw[0] == ' ')
            raw.erase(0, 1);
         a.renderFolder = UnescapeLine(raw);
         sawArrangeLine = true;
      }
      else if (tag == "arrangeimportsync")
      {
         int v = 1;
         in >> v;
         outData.arrangeSettings.importSyncToTempo = v != 0;
      }
      else if (tag == "viewport")
      {
         int open = 0, dock = 1;
         float width = 320.0f, height = 260.0f;
         if (in >> open >> dock >> width >> height)
         {
            outData.viewport.open = (open != 0);
            outData.viewport.dock = std::clamp(dock, 0, 3);
            if (std::isfinite(width) && width > 0.0f)
               outData.viewport.width = width;
            if (std::isfinite(height) && height > 0.0f)
               outData.viewport.height = height;
            int nodeIdx = -1;
            while (in >> nodeIdx)
            {
               outData.viewport.nodes.push_back(nodeIdx);
            }
         }
      }
      // Anything else is from a newer version and is deliberately ignored.
   }

   // Legacy seconds -> ticks, now that the file's own transport bpm is known
   // (the `transport` line may appear after the clips). Done here rather than
   // at parse time so a pre-tick patch lands on exactly the bar/beat it played
   // at, instead of on whatever the app's current tempo happens to be.
   if (!legacyClips.empty())
   {
      const double bpm = (std::isfinite(outData.transport.bpm) && outData.transport.bpm > 0.0f)
                             ? (double)outData.transport.bpm
                             : 120.0;
      auto toTicks = [bpm](double sec) -> int64_t {
         if (!(sec > 0.0)) return 0;
         return (int64_t)llround(sec * bpm / 60.0 * (double)Arrange::kPPQ);
      };
      for (const LegacyClip& lc : legacyClips)
      {
         if (lc.stream < 0 || lc.stream >= (int)outData.streams.size())
            continue;
         ClipRecord c;
         c.startTick = toTicks(lc.startSeconds);
         c.lengthTick = std::max<int64_t>(1, toTicks(lc.lengthSeconds));
         c.legacySrcIndex = lc.srcIndex;
         c.srcOutput = lc.srcOutput;
         c.fadeInTick = std::clamp<int64_t>(toTicks(lc.fadeInSec), 0, c.lengthTick);
         c.fadeOutTick = std::clamp<int64_t>(toTicks(lc.fadeOutSec), 0, c.lengthTick);
         c.gainDb = lc.gainDb;
         c.colorR = lc.colorR;
         c.colorG = lc.colorG;
         c.colorB = lc.colorB;
         c.name = lc.name;
         outData.streams[lc.stream].clips.push_back(c);
      }
      // Clips were written in lane order but the tick rounding above can make
      // two of them abut exactly; sorting here keeps the model's sorted
      // invariant true before anything else looks at them.
      for (StreamRecord& st : outData.streams)
         std::stable_sort(st.clips.begin(), st.clips.end(),
                          [](const ClipRecord& a, const ClipRecord& b) { return a.startTick < b.startTick; });
   }
   std::stable_sort(outData.markers.begin(), outData.markers.end(),
                    [](const MarkerRecord& a, const MarkerRecord& b) { return a.posTick < b.posTick; });
   // A hand-written file (no node with a `flags` line) or a rev 2 one never predates the fix.
   const bool guiSaved = std::any_of(outData.nodes.begin(), outData.nodes.end(),
                                     [](const NodeRecord& n) { return n.hasFlags; });
   if (!sawBlendFix && guiSaved && outData.rev < 2)
      for (StreamRecord& st : outData.streams)
      {
         st.blendMode = BlendModes::LegacyMode(st.blendMode);
         for (ClipRecord& c : st.clips)
            c.blendMode = BlendModes::LegacyMode(c.blendMode);
      }
   if (sawArrangeLine)
   {
      ArrangeSettingsRecord& a = outData.arrangeSettings;
      if (a.timeDisplay != 0 && a.timeDisplay != 1) a.timeDisplay = 0;
      if (a.snapDivision < 0 || a.snapDivision > 64) a.snapDivision = 4; // 0 = snap off (WP6)
      if (!std::isfinite(a.zoom) || a.zoom <= 0.0f) a.zoom = 1.0f;
      if (!std::isfinite(a.scroll) || a.scroll < 0.0f) a.scroll = 0.0f;
      if (a.loopStart < 0) a.loopStart = 0;
      if (a.loopEnd < a.loopStart) a.loopEnd = a.loopStart;
      if (a.dockSide != 0 && a.dockSide != 1) a.dockSide = 0;
      a.renderWidth = std::clamp(a.renderWidth, 16, 16384);
      a.renderHeight = std::clamp(a.renderHeight, 16, 16384);
      a.renderFps = std::clamp(a.renderFps, 1, 240);
      if (a.renderSampleRate < 8000 || a.renderSampleRate > 192000) a.renderSampleRate = 48000;
      a.renderFormat = std::clamp(a.renderFormat, 0, 2);
      a.renderRangeKind = std::clamp(a.renderRangeKind, 0, 3);
      if (a.renderRangeStart < 0) a.renderRangeStart = 0;
      if (a.renderRangeEnd < 0) a.renderRangeEnd = 0;
      if (a.nextId < 1) a.nextId = 1;
   }

   // Ensure primary destination is in targets list if targets is empty
   for (auto& p : outData.performance)
   {
      if (p.targets.empty() && p.dstIndex >= 0 && p.dstParam >= 0)
      {
         PerfTarget pt;
         pt.dstIndex = p.dstIndex;
         pt.dstParam = p.dstParam;
         pt.boolName = p.boolName;
         p.targets.push_back(pt);
      }
      if (p.targetsY.empty() && p.dstIndex >= 0 && p.dstParam2 >= 0)
      {
         PerfTarget pt;
         pt.dstIndex = p.dstIndex;
         pt.dstParam = p.dstParam2;
         p.targetsY.push_back(pt);
      }
   }

   if (outData.nodes.empty())
   {
      outError = "patch contains no nodes";
      return false;
   }
   return true;
}

const std::vector<std::string>& Recents() { return sRecents; }

void NoteRecent(const std::string& path)
{
   if (path.empty())
      return;
   // Moved to the front rather than appended, so reopening a patch does not
   // leave duplicates scattered through the list.
   sRecents.erase(std::remove(sRecents.begin(), sRecents.end(), path), sRecents.end());
   sRecents.insert(sRecents.begin(), path);
   if (sRecents.size() > kMaxRecents)
      sRecents.resize(kMaxRecents);
   SaveRecents();
}

void LoadRecents()
{
   sRecents.clear();
   const std::string path = RecentsPath();
   if (path.empty())
      return;
   std::ifstream file(AppPaths::FsPath(path));
   std::string line;
   while (std::getline(file, line) && sRecents.size() < kMaxRecents)
   {
      if (!line.empty())
         sRecents.push_back(line);
   }
}

void SaveRecents()
{
   const std::string path = RecentsPath();
   if (path.empty())
      return;
   std::ofstream file(AppPaths::FsPath(path));
   for (const std::string& entry : sRecents)
      file << entry << "\n";
}
}
