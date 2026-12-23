#include "HeadlessJob.h"
#include "core/Provenance.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <sys/types.h>
#endif
#include "platform/AppPaths.h"

namespace Headless
{
   namespace
   {
      bool ParseNumber(const char* s, double& out)
      {
         if (s == nullptr || *s == '\0')
            return false;
         char* end = nullptr;
         const double v = std::strtod(s, &end);
         if (end == s || *end != '\0')
            return false;
         out = v;
         return true;
      }

      std::string Num(double v)
      {
         char buf[64];
         std::snprintf(buf, sizeof(buf), "%.6g", v);
         return buf;
      }

      void IssuesJson(std::string& s, const std::vector<Issue>& list)
      {
         s += "[";
         for (size_t i = 0; i < list.size(); i++)
         {
            const Issue& is = list[i];
            if (i > 0)
               s += ",";
            s += "{\"code\":\"" + JsonEscape(is.code) + "\"";
            if (is.node >= 0)
               s += ",\"node\":" + std::to_string(is.node);
            if (is.line > 0)
               s += ",\"line\":" + std::to_string(is.line);
            s += ",\"message\":\"" + JsonEscape(is.message) + "\"";
            if (!is.hint.empty())
               s += ",\"hint\":\"" + JsonEscape(is.hint) + "\"";
            if (is.promoted)
               s += ",\"promoted\":true";
            s += "}";
         }
         s += "]";
      }
   }

   bool ParseTimes(const std::string& list, std::vector<double>& out)
   {
      out.clear();
      size_t pos = 0;
      while (pos <= list.size())
      {
         size_t comma = list.find(',', pos);
         if (comma == std::string::npos)
            comma = list.size();
         double v = 0.0;
         const std::string tok = list.substr(pos, comma - pos);
         if (!ParseNumber(tok.c_str(), v) || v < 0.0)
            return false;
         out.push_back(v);
         pos = comma + 1;
      }
      std::sort(out.begin(), out.end());
      return !out.empty();
   }

   static bool ParseSize(const std::string& text, int& w, int& h)
   {
      int a = 0, b = 0;
      char tail = 0;
      if (std::sscanf(text.c_str(), "%dx%d%c", &a, &b, &tail) != 2 || a < 1 || b < 1 || a > 16384 || b > 16384)
         return false;
      w = a;
      h = b;
      return true;
   }

   bool ParseWhen(const std::string& text, Job& job)
   {
      std::vector<double> times;
      long long a = 0, b = 0;
      char tail = 0;
      if (text == "preview")
      {
         job.preview = true;
         job.frameFrom = job.frameTo = -1;
         job.times.clear();
         return true;
      }
      if (text.rfind("frames:", 0) == 0)
      {
         if (std::sscanf(text.c_str() + 7, "%lld-%lld%c", &a, &b, &tail) != 2 || a < 0 || b < a || b - a > 1000000)
            return false;
         job.preview = false;
         job.frameFrom = a;
         job.frameTo = b;
         job.times.clear();
         return true;
      }
      if (!ParseTimes(text, times))
         return false;
      job.preview = false;
      job.frameFrom = job.frameTo = -1;
      job.times = times;
      return true;
   }

   void ResolveTimes(Job& job, double shotSeconds)
   {
      const double fps = (double)job.fps;
      if (job.frameFrom >= 0)
      {
         job.times.clear();
         for (long long f = job.frameFrom; f <= job.frameTo; f++)
            job.times.push_back((double)f / fps);
      }
      else if (job.preview)
      {
         const long long first = (long long)(job.start * fps + 0.5);
         const long long count = std::max(1LL, (long long)((job.duration > 0.0 ? job.duration : shotSeconds) * fps + 0.5));
         job.times.clear();
         for (long long f : { first, first + count / 2, first + count - 1 })
            if (job.times.empty() || (double)f / fps > job.times.back())
               job.times.push_back((double)f / fps);
      }
   }

   bool ApplyJobOption(Job& job, const std::string& column, std::string& error)
   {
      const size_t eq = column.find('=');
      const std::string key = column.substr(0, eq), value = eq == std::string::npos ? std::string() : column.substr(eq + 1);
      double v = 0.0;
      bool ok = true;
      if (key == "preview" && eq == std::string::npos)
         ok = ParseWhen("preview", job);
      else if (key == "clean" && eq == std::string::npos)
         job.sets.clear();
      else if (key == "times")
         ok = ParseWhen(value, job);
      else if (key == "frames")
         ok = ParseWhen("frames:" + value, job);
      else if (key == "fps")
      {
         ok = ParseNumber(value.c_str(), v) && v >= 1.0 && v <= 240.0 && v == (double)(int)v;
         if (ok) job.fps = (int)v;
      }
      else if (key == "start")
      {
         ok = ParseNumber(value.c_str(), v) && v >= 0.0;
         if (ok) job.start = v;
      }
      else if (key == "duration")
      {
         ok = ParseNumber(value.c_str(), v) && v > 0.0;
         if (ok) job.duration = v;
      }
      else if (key == "size")
         ok = ParseSize(value, job.sizeW, job.sizeH);
      else if (key == "render-size")
         ok = ParseSize(value, job.renderW, job.renderH);
      else if (key == "node")
         job.node = value;
      else if (key == "output")
         job.output = value;
      else if (key == "set")
      {
         const size_t dot = value.find('.'), e2 = value.find('=');
         ok = dot != std::string::npos && e2 != std::string::npos && dot > 0 && e2 >= dot + 2;
         if (ok) job.sets.push_back(value);
      }
      else
      {
         error = "unknown column '" + column + "' (want times=, frames=, preview, fps=, start=, duration=, size=, render-size=, node=, output=, set=, clean)";
         return false;
      }
      if (!ok)
         error = "column '" + column + "' has a value it can't use";
      return ok;
   }

   bool ParseArgs(int argc, char** argv, Job& job, std::string& usageError)
   {
      job = Job();
      usageError.clear();
      if (argc < 2 || argv[1] == nullptr)
         return false;

      const std::string first = argv[1];
      int positional = 0;
      if (first == "--render")
      {
         job.mode = Mode::Render;
         positional = 2;
      }
      else if (first == "--frame")
      {
         job.mode = Mode::Frame;
         positional = 3;
      }
      else if (first == "--frames-dir")
      {
         job.mode = Mode::Frames;
         positional = 2;
      }
      else if (first == "--audio-summary")
      {
         job.mode = Mode::AudioSummary;
         positional = 2;
      }
      else if (first == "--audio-daemon")
      {
         job.mode = Mode::AudioDaemon;
         return true;
      }
      else if (first == "--describe")
      {
         job.mode = Mode::Describe;
         for (int i = 2; i < argc; i++)
         {
            const std::string a = argv[i];
            if (a == "--json" && i + 1 < argc)
               job.jsonPath = argv[++i];
            else if (a.rfind("--", 0) == 0)
            {
               usageError = "unknown option " + a;
               return true;
            }
            else if (job.describeType.empty())
               job.describeType = a;
            else
            {
               usageError = "usage: Infinite --describe [<type name>] [--json <file>]";
               return true;
            }
         }
         return true;
      }
      else if (first == "--validate")
      {
         job.mode = Mode::Validate;
         std::vector<std::string> pos;
         for (int i = 2; i < argc; i++)
         {
            const std::string a = argv[i];
            if (a == "--json" && i + 1 < argc)
               job.jsonPath = argv[++i];
            else if (a == "--for-render")
               job.forRender = true;
            else if (a == "--lenient")
               job.lenient = true;
            else if (a.rfind("--", 0) == 0)
            {
               usageError = "unknown option " + a;
               return true;
            }
            else
               pos.push_back(a);
         }
         if (pos.size() != 1)
         {
            usageError = "usage: Infinite --validate <patch.inf> [--for-render] [--lenient] [--json <file>]";
            return true;
         }
         job.patch = pos[0];
         return true;
      }
      else if (first == "--explain")
      {
         job.mode = Mode::Explain;
         std::vector<std::string> pos;
         for (int i = 2; i < argc; i++)
         {
            const std::string a = argv[i];
            if (a == "--json")
               job.explainJson = true;
            else if (a == "--all")
               job.explainAll = true;
            else if (a == "--lenient")
               job.lenient = true;
            else if (a.rfind("--", 0) == 0)
            {
               usageError = "unknown option " + a;
               return true;
            }
            else
               pos.push_back(a);
         }
         if (pos.size() != 1)
         {
            usageError = "usage: Infinite --explain <patch.inf> [--json] [--all] [--lenient]";
            return true;
         }
         job.patch = pos[0];
         return true;
      }
      else if (first == "--edit")
      {
         job.mode = Mode::Edit;
         std::vector<std::string> pos;
         for (int i = 2; i < argc; i++)
         {
            const std::string a = argv[i];
            if (a == "--json" && i + 1 < argc)
               job.jsonPath = argv[++i];
            else if (a == "--lenient")
               job.lenient = true;
            else if (a == "--serve")
               job.serve = true;
            else if (a == "--replay" && i + 1 < argc)
               job.replay = argv[++i];
            else if (a == "--idle" && i + 1 < argc)
               job.idleSec = 60.0 * std::atof(argv[++i]);
            else if (a.rfind("--", 0) == 0)
            {
               usageError = "unknown option " + a;
               return true;
            }
            else
               pos.push_back(a);
         }
         if (job.serve)
         {
            if (pos.size() > 1)
            {
               usageError = "usage: Infinite --edit [patch.inf] --serve [--idle <minutes>] [--replay <log>]";
               return true;
            }
            job.patch = pos.empty() ? std::string() : pos[0];
            job.timeoutSec = 1e9; // it ends when asked to, or when nobody has asked anything for --idle minutes
            return true;
         }
         if (pos.size() != 3)
         {
            usageError = "usage: Infinite --edit <patch.inf> <calls.json> <out.inf> [--lenient] [--json <file>]";
            return true;
         }
         job.patch = pos[0];
         job.calls = pos[1];
         job.out = pos[2];
         return true;
      }
      else if (first == "--pack")
      {
         job.mode = Mode::Pack;
         std::vector<std::string> pos;
         for (int i = 2; i < argc; i++)
         {
            const std::string a = argv[i];
            if (a == "--json" && i + 1 < argc)
               job.jsonPath = argv[++i];
            else if (a.rfind("--", 0) == 0)
            {
               usageError = "unknown option " + a;
               return true;
            }
            else
               pos.push_back(a);
         }
         if (pos.size() != 2)
         {
            usageError = "usage: Infinite --pack <patch.inf> <folder/> [--json <file>]";
            return true;
         }
         job.patch = pos[0];
         job.out = pos[1];
         return true;
      }
      else if (first == "--canonicalize")
      {
         job.mode = Mode::Canonicalize;
         std::vector<std::string> pos;
         for (int i = 2; i < argc; i++)
         {
            const std::string a = argv[i];
            if (a == "--json" && i + 1 < argc)
               job.jsonPath = argv[++i];
            else if (a == "--keep-ids")
               job.keepIds = true;
            else if (a == "--lenient")
               job.lenient = true;
            else if (a.rfind("--", 0) == 0)
            {
               usageError = "unknown option " + a;
               return true;
            }
            else
               pos.push_back(a);
         }
         if (pos.size() != 2)
         {
            usageError = "usage: Infinite --canonicalize <in.inf> <out.inf> [--keep-ids] [--lenient] [--json <file>]";
            return true;
         }
         job.patch = pos[0];
         job.out = pos[1];
         return true;
      }
      else if (first == "--version")
      {
         job.mode = Mode::Version;
         for (int i = 2; i < argc; i++)
            if (std::strcmp(argv[i], "--json") == 0)
               job.json = true;
         return true;
      }
      else
         return false;

      std::vector<std::string> pos;
      for (int i = 2; i < argc; i++)
      {
         const std::string a = argv[i];
         auto next = [&](const char* flag) -> const char*
         {
            if (i + 1 >= argc)
            {
               usageError = std::string(flag) + " needs a value";
               return nullptr;
            }
            return argv[++i];
         };
         auto numFlag = [&](const char* flag, double& dst) -> bool
         {
            const char* v = next(flag);
            if (v == nullptr)
               return false;
            if (!ParseNumber(v, dst))
            {
               usageError = std::string(flag) + " needs a number, got '" + v + "'";
               return false;
            }
            return true;
         };

         if (a == "--start")
         {
            if (!numFlag("--start", job.start))
               return true;
            if (job.start < 0.0)
            {
               usageError = "--start must be >= 0";
               return true;
            }
         }
         else if (a == "--duration")
         {
            if (!numFlag("--duration", job.duration))
               return true;
            if (job.duration <= 0.0)
            {
               usageError = "--duration must be > 0";
               return true;
            }
         }
         else if (a == "--fps")
         {
            double v = 0.0;
            if (!numFlag("--fps", v))
               return true;
            if (v < 1.0 || v > 240.0 || v != (double)(int)v)
            {
               usageError = "--fps must be a whole number 1..240";
               return true;
            }
            job.fps = (int)v;
            job.fpsGiven = true;
         }
         else if (a == "--sample-rate")
         {
            if (!numFlag("--sample-rate", job.sampleRate))
               return true;
            if (job.sampleRate < 8000.0 || job.sampleRate > 384000.0)
            {
               usageError = "--sample-rate must be 8000..384000";
               return true;
            }
         }
         else if (a == "--timeout")
         {
            if (!numFlag("--timeout", job.timeoutSec))
               return true;
         }
         else if (a == "--output")
         {
            const char* v = next("--output");
            if (v == nullptr)
               return true;
            job.output = v;
         }
         else if (a == "--json")
         {
            const char* v = next("--json");
            if (v == nullptr)
               return true;
            job.jsonPath = v;
         }
         else if (a == "--wav" && job.mode == Mode::AudioSummary)
         {
            const char* v = next("--wav");
            if (v == nullptr)
               return true;
            job.wavPath = v;
         }
         else if (a == "--diagnostic-png" && job.mode == Mode::AudioSummary)
         {
            const char* v = next("--diagnostic-png");
            if (v == nullptr)
               return true;
            job.diagnosticPng = v;
         }
         else if (a == "--batch" && (job.mode == Mode::AudioSummary || job.mode == Mode::Frame))
         {
            const char* v = next("--batch");
            if (v == nullptr)
               return true;
            job.batch = v;
         }
         else if (a == "--serve" && job.mode == Mode::Frame)
            job.serve = true;
         else if ((a == "--notes" || a == "--note-map" || a == "--stems" || a == "--stems-dir") && job.mode == Mode::AudioSummary)
         {
            const char* v = next(a.c_str());
            if (v == nullptr)
               return true;
            if (a == "--notes")
               job.notes = v;
            else if (a == "--note-map")
               job.noteMap = v;
            else if (a == "--stems-dir")
               job.stemsDir = v;
            else
            {
               std::string list = v;
               size_t from = 0;
               while (from <= list.size())
               {
                  const size_t comma = list.find(',', from);
                  const std::string item = list.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
                  if (!item.empty())
                     job.stems.push_back(item);
                  if (comma == std::string::npos)
                     break;
                  from = comma + 1;
               }
            }
         }
         else if (a == "--contact-sheet" && job.mode == Mode::Frame)
         {
            const char* v = next("--contact-sheet");
            if (v == nullptr)
               return true;
            job.contactSheet = v;
         }
         else if (a == "--repeat" && job.mode == Mode::Frame)
         {
            const char* v = next("--repeat");
            if (v == nullptr)
               return true;
            job.repeat = std::atoi(v);
            if (job.repeat < 1 || job.repeat > 8)
            {
               usageError = "--repeat takes 1..8";
               return true;
            }
         }
         else if (a == "--node" && (job.mode == Mode::Frame || job.mode == Mode::Frames || job.mode == Mode::Render))
         {
            const char* v = next("--node");
            if (v == nullptr)
               return true;
            job.node = v;
         }
         else if (a == "--geometry" && (job.mode == Mode::Frame || job.mode == Mode::Frames))
         {
            const char* v = next("--geometry");
            if (v == nullptr)
               return true;
            job.geometry = v;
         }
         else if (a == "--set")
         {
            const char* v = next("--set");
            if (v == nullptr)
               return true;
            const std::string spec = v;
            const size_t dot = spec.find('.'), eq = spec.find('=');
            if (dot == std::string::npos || eq == std::string::npos || dot == 0 || eq < dot + 2)
            {
               usageError = "--set needs <node>.<param>=<value>, got '" + spec + "'";
               return true;
            }
            job.sets.push_back(spec);
         }
         else if (a == "--range" && job.mode == Mode::Frames)
         {
            const char* v = next("--range");
            if (v == nullptr)
               return true;
            if (!ParseWhen(std::string("frames:") + v, job))
            {
               usageError = std::string("--range needs A-B (frame numbers, both included), got '") + v + "'";
               return true;
            }
         }
         else if (a == "--finish-script" && job.mode == Mode::Frames)
         {
            const char* v = next("--finish-script");
            if (v == nullptr)
               return true;
            job.finishScript = v;
         }
         else if (a == "--alpha" && job.mode == Mode::Frames)
            job.alpha = true;
         else if (a == "--bpm")
         {
            if (!numFlag("--bpm", job.bpm))
               return true;
            if (job.bpm < 1.0 || job.bpm > 999.0)
            {
               usageError = "--bpm must be 1..999";
               return true;
            }
         }
         else if (a == "--size" && (job.mode == Mode::Frame || job.mode == Mode::Frames || job.mode == Mode::Render))
         {
            const char* v = next("--size");
            if (v == nullptr)
               return true;
            if (!ParseSize(v, job.sizeW, job.sizeH))
            {
               usageError = std::string("--size needs WxH between 1x1 and 16384x16384, got '") + v + "'";
               return true;
            }
         }
         else if (a == "--render-size" && (job.mode == Mode::Frame || job.mode == Mode::Frames))
         {
            const char* v = next("--render-size");
            if (v == nullptr)
               return true;
            if (!ParseSize(v, job.renderW, job.renderH))
            {
               usageError = std::string("--render-size needs WxH between 1x1 and 16384x16384, got '") + v + "'";
               return true;
            }
         }
         else if (a == "--depth" && job.mode == Mode::Frames)
         {
            double v = 0.0;
            if (!numFlag("--depth", v))
               return true;
            if (v != 8.0 && v != 16.0)
            {
               usageError = "--depth must be 8 or 16";
               return true;
            }
            job.depth = (int)v;
         }
         else if (a == "--png-level" && (job.mode == Mode::Frame || job.mode == Mode::Frames))
         {
            double v = 0.0;
            if (!numFlag("--png-level", v))
               return true;
            if (v < 0.0 || v > 9.0 || v != (double)(int)v)
            {
               usageError = "--png-level must be a whole number 0..9";
               return true;
            }
            job.pngLevel = (int)v;
         }
         else if (a == "--codec" && job.mode == Mode::Render)
         {
            const char* v = next("--codec");
            if (v == nullptr)
               return true;
            job.codec = v;
            if (job.codec != "h264" && job.codec != "prores4444")
            {
               usageError = "--codec must be h264 or prores4444, got '" + job.codec + "'";
               return true;
            }
         }
         else if (a == "--no-audio")
            job.noAudio = true;
         else if (a == "--timeline" && (job.mode == Mode::AudioSummary || job.mode == Mode::Render))
            job.timeline = true;
         else if (a == "--plugin-params" && (job.mode == Mode::Render || job.mode == Mode::AudioSummary))
            job.pluginParams = true;
         else if (a == "--plugin-state" && (job.mode == Mode::Render || job.mode == Mode::AudioSummary))
            job.pluginState = true;
         else if (a == "--lenient")
            job.lenient = true;
         else if (a.rfind("--", 0) == 0)
         {
            usageError = "unknown option " + a;
            return true;
         }
         else
            pos.push_back(a);
      }

      if ((int)pos.size() != positional)
      {
         usageError = job.mode == Mode::Render
                         ? "usage: Infinite --render <patch.inf> <out.mp4|mov> [options]"
                         : job.mode == Mode::Frames
                              ? "usage: Infinite --frames-dir <patch.inf> <out_dir> (--duration S [--start S] | --range A-B) [--fps N] [--alpha] [--node <index[:output]>] [options]"
                         : job.mode == Mode::AudioSummary
                              ? "usage: Infinite --audio-summary <patch.inf> <out.json> [--start S] [--duration S] [--wav <out.wav>] [--diagnostic-png <out.png>] [--notes <events.json> --note-map <map.json>] [--stems <id>,<id> --stems-dir <dir>] [options]"
                              : "usage: Infinite --frame <patch.inf> <T[,T...]> <out.png|out_dir/> [--contact-sheet <sheet.png>] [--repeat N] [options]";
         return true;
      }

      if (job.notes.empty() != job.noteMap.empty())
      {
         usageError = "--notes and --note-map go together: events file and the map from event type to note target";
         return true;
      }
      if (job.timeline && !job.output.empty())
      {
         usageError = "--timeline measures the arrangement mix; --output picks a canvas sink, which Timeline mode does not feed";
         return true;
      }
      if (job.timeline && !job.node.empty())
      {
         usageError = "--timeline renders the arrangement; --node taps a canvas node, which the Timeline does not draw";
         return true;
      }
      if (!job.stems.empty() && job.stemsDir.empty())
      {
         usageError = "--stems needs --stems-dir <dir> to say where the per-node WAVs go";
         return true;
      }
      if (job.mode == Mode::Frames && job.duration <= 0.0 && job.frameFrom < 0)
      {
         usageError = "--frames-dir needs --duration S or --range A-B";
         return true;
      }
      if (job.mode == Mode::Render && !job.node.empty() && job.duration <= 0.0)
      {
         usageError = "--render --node needs --duration S (there is no Output to take the length from)";
         return true;
      }
      if (job.serve && job.batch.empty())
      {
         usageError = "--serve needs --batch <queue.txt>: the file new jobs are appended to";
         return true;
      }
      if (!job.geometry.empty() && job.node.empty())
      {
         usageError = "--geometry needs --node <index>: the 3D node whose geometry to write";
         return true;
      }
      if (job.mode == Mode::Render && job.sizeW > 0 && job.node.empty())
      {
         usageError = "--size with --render needs --node: an Output renders at its own size";
         return true;
      }
      job.patch = pos[0];
      if (job.mode == Mode::Render || job.mode == Mode::AudioSummary || job.mode == Mode::Frames)
         job.out = pos[1];
      else
      {
         if (!ParseWhen(pos[1], job))
         {
            usageError = "--frame times must be comma-separated non-negative seconds, frames:A-B or preview, got '" + pos[1] + "'";
            return true;
         }
         job.out = pos[2];
      }
      return true;
   }

   bool IsAdvisory(const std::string& code)
   {
      // W_OUT_OF_RANGE stays advisory until a real corpus of GUI-saved patches has been
      // checked to give zero hits (docs/fix-briefs/headless-engine.md 3.1b); the corpus in
      // this repo is one file, which is not enough to promote it.
      return code == "W_UNUSED_NODE" || code == "W_NO_OUTPUT" || code == "W_DURATION_ROUNDED" || code == "W_OUT_OF_RANGE" ||
             code == "W_OVERRIDDEN_BY_MODULATION" || code == "W_UNMAPPED_EVENT" || code == "W_NOTE_PAN_IGNORED" || code == "W_CLIPPING" || code == "W_SILENT" || code == "W_BLACK_FRAME" ||
             code == "W_SCENE_EMPTY";   // a bare 3D View stage is a valid start
   }

   void PromoteWarnings(std::vector<Issue>& warnings, std::vector<Issue>& errors)
   {
      std::vector<Issue> keep;
      for (Issue& w : warnings)
      {
         if (IsAdvisory(w.code))
            keep.push_back(w);
         else
         {
            w.promoted = true;
            errors.push_back(w);
         }
      }
      warnings.swap(keep);
   }

   int ExitCodeFor(const Status& status)
   {
      if (status.ok && status.errors.empty())
         return 0;
      if (status.errors.empty())
         return 5;
      const std::string& c = status.errors.front().code;
      if (c == "E_USAGE" || c == "E_UNSUPPORTED_CONTAINER" || c == "E_UNSUPPORTED_CODEC" || c == "E_UNSUPPORTED_DEPTH")
         return 2;
      if (c == "E_LOAD" || c == "E_NO_OUTPUT" || c == "E_NO_AUDIO" || c == "E_AMBIGUOUS_OUTPUT" || c == "E_UNKNOWN_TYPE" ||
          c == "E_BAD_SLOT" || c == "E_KIND_MISMATCH" || c == "E_DANGLING" || c == "E_CYCLE" ||
          c == "E_DUPLICATE_INDEX" || c == "E_DUPLICATE_ID" || c == "E_BAD_ID" || c == "E_BAD_REF" || c == "E_BAD_KEY" || c == "E_BAD_VALUE" || c == "E_SLOT_TAKEN" || c == "E_NOT_A_MODULATOR" || c == "E_BAD_PARAM" ||
          c == "E_FIELD_COMPILE" || c == "E_FORMULA_COMPILE" || c == "E_EXPR_COMPILE" || c == "E_EDIT")
         return 3;
      if (c == "E_HARDWARE_SOURCE")
         return 4;
      if (c == "E_TIMEOUT" || c == "E_PROBE_TIMEOUT")
         return 6;
      // Any promoted warning is a patch problem, whatever came first.
      for (const Issue& e : status.errors)
         if (e.code.rfind("W_", 0) == 0)
            return 3;
      return 5;
   }

   std::string JsonEscape(const std::string& s)
   {
      std::string o;
      o.reserve(s.size() + 8);
      for (unsigned char c : s)
      {
         switch (c)
         {
         case '"': o += "\\\""; break;
         case '\\': o += "\\\\"; break;
         case '\n': o += "\\n"; break;
         case '\r': o += "\\r"; break;
         case '\t': o += "\\t"; break;
         default:
            if (c < 0x20)
            {
               char buf[8];
               std::snprintf(buf, sizeof(buf), "\\u%04x", c);
               o += buf;
            }
            else
               o += (char)c;
         }
      }
      return o;
   }

   std::string StatusToJson(const Status& st)
   {
      std::string s = "{";
      s += std::string("\"ok\":") + (st.ok && st.errors.empty() ? "true" : "false");
      s += ",\"mode\":\"" + JsonEscape(st.mode) + "\"";
      s += ",\"patch\":\"" + JsonEscape(st.patch) + "\"";
      s += ",\"out\":\"" + JsonEscape(st.out) + "\"";
      s += ",\"frames\":" + std::to_string(st.frames);
      s += ",\"fps\":" + std::to_string(st.fps);
      s += ",\"size\":[" + std::to_string(st.width) + "," + std::to_string(st.height) + "]";
      s += ",\"audio\":{\"sample_rate\":" + Num(st.audioSampleRate) + ",\"frames\":" +
           std::to_string(st.audioFrames) + "}";
      s += ",\"elapsed_ms\":" + std::to_string(st.elapsedMs);
      if (!st.statusText.empty())
         s += ",\"status\":\"" + JsonEscape(st.statusText) + "\"";
      s += ",\"files\":[";
      for (size_t i = 0; i < st.files.size(); i++)
         s += (i ? ",\"" : "\"") + JsonEscape(st.files[i]) + "\"";
      s += "]";
      for (const std::string& frag : st.extraJson)
         s += "," + frag;
      s += ",\"warnings\":";
      IssuesJson(s, st.warnings);
      s += ",\"errors\":";
      IssuesJson(s, st.errors);
      // Same object every agent-facing tool result carries (Provenance.h).
      s += ",\"attribution\":" + Provenance::AttributionJson();
      s += "}";
      return s;
   }

   namespace
   {
      // A long render's mdat box is past 2 GB, beyond a 32-bit long (Windows).
      int SeekForward(FILE* f, uint64_t bytes)
      {
#ifdef _WIN32
         return _fseeki64(f, (__int64)bytes, SEEK_CUR);
#else
         return fseeko(f, (off_t)bytes, SEEK_CUR);
#endif
      }
   }

   bool MovieHasIndex(const std::string& path)
   {
      FILE* f = AppPaths::OpenFile(path, "rb");
      if (f == nullptr)
         return false;
      bool found = false;
      unsigned char head[16];
      // Walk top-level ISO BMFF boxes: 32-bit size + type, size 1 = 64-bit
      // size follows, size 0 = runs to end of file.
      while (!found && std::fread(head, 1, 8, f) == 8)
      {
         uint64_t size = ((uint64_t)head[0] << 24) | ((uint64_t)head[1] << 16) | ((uint64_t)head[2] << 8) | head[3];
         uint64_t headerBytes = 8;
         if (size == 1)
         {
            if (std::fread(head + 8, 1, 8, f) != 8)
               break;
            size = 0;
            for (int i = 8; i < 16; i++)
               size = (size << 8) | head[i];
            headerBytes = 16;
         }
         if (std::memcmp(head + 4, "moov", 4) == 0)
            found = true;
         else if (size == 0 || size < headerBytes)
            break;
         else if (SeekForward(f, size - headerBytes) != 0)
            break;
      }
      std::fclose(f);
      return found;
   }

   int Emit(const Job& job, const Status& status)
   {
      const std::string json = StatusToJson(status);
      if (!job.jsonPath.empty())
      {
         if (FILE* f = AppPaths::OpenFile(job.jsonPath, "wb"))
         {
            std::fwrite(json.data(), 1, json.size(), f);
            std::fputc('\n', f);
            std::fclose(f);
         }
         else
            std::fprintf(stderr, "could not write %s\n", job.jsonPath.c_str());
      }
      if (!status.stdoutText.empty())
      {
         // The status JSON stays the last line on its own, whatever came before it.
         std::fputs(status.stdoutText.c_str(), stdout);
         if (status.stdoutText.back() != '\n')
            std::fputc('\n', stdout);
      }
      std::fprintf(stdout, "%s\n", json.c_str());
      std::fflush(stdout);
      return ExitCodeFor(status);
   }
}
