#include "app/AudioDaemon.h"

#include "app/graph/OfflineGraph.h"
#include "audio/AudioFileWriter.h"
#include "audio/AudioOptimizer.h"
#include "core/AudioSummary.h"
#include "core/HeadlessJob.h"
#include "core/Patch.h"
#include "core/PatchSchema.h"
#include "core/Provenance.h"

#include "json.hpp"
#include "platform/AppPaths.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#endif

using json = nlohmann::json;

namespace app
{
   namespace
   {
      bool ParamKeyMatches(const std::string& storedKey, const std::string& param)
      {
         if (storedKey == param)
            return true;
         // Patch::NodeRecord stores typed keys like "f freq", "i waveform", "b mute".
         return storedKey.size() == param.size() + 2 &&
                storedKey[1] == ' ' &&
                (storedKey[0] == 'f' || storedKey[0] == 'i' || storedKey[0] == 'b' || storedKey[0] == 's') &&
                storedKey.compare(2, param.size(), param) == 0;
      }

      std::string FormatParamForKey(const std::string& storedKey, double v)
      {
         if (storedKey.size() >= 2 && storedKey[1] == ' ')
         {
            if (storedKey[0] == 'i')
               return std::to_string((long long)std::llround(v));
            if (storedKey[0] == 'b')
               return (v >= 0.5) ? "1" : "0";
         }
         char buf[64];
         std::snprintf(buf, sizeof(buf), "%.9g", v);
         return buf;
      }

      std::string FormatParamValue(double v)
      {
         char buf[64];
         std::snprintf(buf, sizeof(buf), "%.9g", v);
         return buf;
      }

      bool ParseNodeIndexRef(const json& j, int& outIdx, std::string& outRef)
      {
         outIdx = -1;
         outRef.clear();
         if (j.is_number_integer())
         {
            outIdx = j.get<int>();
            outRef = std::to_string(outIdx);
            return true;
         }
         if (j.is_string())
         {
            outRef = j.get<std::string>();
            char* end = nullptr;
            const long v = std::strtol(outRef.c_str(), &end, 10);
            if (end != outRef.c_str() && *end == '\0')
               outIdx = (int)v;
            return !outRef.empty();
         }
         return false;
      }

      int ResolveNodeIndex(const Patch::Data& data, int idx, const std::string& ref)
      {
         if (idx >= 0)
         {
            for (const Patch::NodeRecord& n : data.nodes)
               if (n.index == idx)
                  return n.index;
         }
         if (!ref.empty())
         {
            for (const Patch::NodeRecord& n : data.nodes)
               if (!n.id.empty() && n.id == ref)
                  return n.index;
         }
         return -1;
      }

      bool IsAudioSinkType(const std::string& typeName)
      {
         return typeName == "Audio Out" || typeName == "Output" || typeName == "Spatial Mixer";
      }

      // Ensures parent directories exist for an output file path.
      void EnsureParentDir(const std::string& path)
      {
         if (path.empty())
            return;
         std::error_code ec;
         const auto parent = std::filesystem::path(path).parent_path();
         if (!parent.empty())
            std::filesystem::create_directories(parent, ec);
      }

      bool WriteStereoWav(const std::string& path,
                          const std::vector<float>& L,
                          const std::vector<float>& R,
                          double sampleRate,
                          std::string& outError)
      {
         EnsureParentDir(path);
         const int frames = (int)std::min(L.size(), R.size());
         if (frames <= 0)
         {
            outError = "cannot write empty WAV buffer";
            return false;
         }
         AudioFileWriter writer;
         if (!writer.Open(path, sampleRate, 2, AudioFileWriter::Format::Wav, 24))
         {
            outError = "could not create WAV file: " + path;
            return false;
         }
         constexpr int kChunk = 4096;
         std::vector<float> interleaved((size_t)kChunk * 2);
         int done = 0;
         while (done < frames)
         {
            const int n = std::min(kChunk, frames - done);
            for (int i = 0; i < n; i++)
            {
               interleaved[(size_t)i * 2] = L[(size_t)(done + i)];
               interleaved[(size_t)i * 2 + 1] = R[(size_t)(done + i)];
            }
            writer.Append(interleaved.data(), n);
            done += n;
         }
         writer.Close();
         return true;
      }

      bool ReadFileText(const std::string& path, std::string& outText)
      {
         std::ifstream in(AppPaths::FsPath(path), std::ios::binary);
         if (!in)
            return false;
         std::ostringstream ss;
         ss << in.rdbuf();
         outText = ss.str();
         return true;
      }

      bool WriteFileText(const std::string& path, const std::string& text, std::string& outError)
      {
         EnsureParentDir(path);
         std::ofstream out(AppPaths::FsPath(path), std::ios::binary);
         if (!out)
         {
            outError = "could not write file: " + path;
            return false;
         }
         out.write(text.data(), (std::streamsize)text.size());
         return (bool)out;
      }

      bool LoadPatchFromRequest(const json& req, Patch::Data& outData, std::string& outRawText, std::string& outError)
      {
         outData = Patch::Data();
         outRawText.clear();
         if (req.contains("patch_text") && req["patch_text"].is_string() && !req["patch_text"].get<std::string>().empty())
         {
            outRawText = req["patch_text"].get<std::string>();
            if (!Patch::ReadText(outRawText, outData, outError))
               return false;
         }
         else if (req.contains("patch_path") && req["patch_path"].is_string() && !req["patch_path"].get<std::string>().empty())
         {
            const std::string path = req["patch_path"].get<std::string>();
            if (!ReadFileText(path, outRawText))
            {
               outError = "could not read patch_path: " + path;
               return false;
            }
            if (!Patch::ReadText(outRawText, outData, outError))
               return false;
         }
         else
         {
            outError = "request needs patch_path or patch_text";
            return false;
         }

         if (outData.hasNamedRefs)
         {
            PatchSchema::Env env;
            env.schema = [](const std::string&) -> const PatchSchema::TypeSchema* { return nullptr; };
            std::vector<Headless::Issue> errs;
            PatchSchema::Resolve(outData, env, errs);
            if (!errs.empty())
            {
               outError = errs.front().code + ": " + errs.front().message;
               return false;
            }
         }
         return true;
      }

      bool ParseOverrides(const json& req, std::vector<DaemonKnobOverride>& outOverrides, std::string& outError)
      {
         outOverrides.clear();
         if (!req.contains("overrides") || req["overrides"].is_null())
            return true;
         if (!req["overrides"].is_array())
         {
            outError = "overrides must be an array";
            return false;
         }
         for (const json& item : req["overrides"])
         {
            if (!item.is_object())
            {
               outError = "each override must be an object";
               return false;
            }
            DaemonKnobOverride ov;
            if (!item.contains("node") || !ParseNodeIndexRef(item["node"], ov.node, ov.nodeRef))
            {
               outError = "override missing valid node";
               return false;
            }
            if (!item.contains("param") || !item["param"].is_string() || item["param"].get<std::string>().empty())
            {
               outError = "override missing valid param";
               return false;
            }
            ov.param = item["param"].get<std::string>();
            if (!item.contains("value") || !item["value"].is_number())
            {
               outError = "override missing numeric value";
               return false;
            }
            ov.value = item["value"].get<double>();
            outOverrides.push_back(std::move(ov));
         }
         return true;
      }

      bool ParseKnobs(const json& req, std::vector<AudioOptimizer::KnobSpec>& outKnobs, std::string& outError)
      {
         outKnobs.clear();
         if (!req.contains("knobs") || !req["knobs"].is_array() || req["knobs"].empty())
         {
            outError = "optimize requires a non-empty knobs array";
            return false;
         }
         for (const json& item : req["knobs"])
         {
            if (!item.is_object())
            {
               outError = "each knob must be an object";
               return false;
            }
            AudioOptimizer::KnobSpec k;
            if (!item.contains("node") || !ParseNodeIndexRef(item["node"], k.node, k.nodeRef))
            {
               outError = "knob missing valid node";
               return false;
            }
            if (!item.contains("param") || !item["param"].is_string() || item["param"].get<std::string>().empty())
            {
               outError = "knob missing valid param";
               return false;
            }
            k.param = item["param"].get<std::string>();
            if (!item.contains("min") || !item["min"].is_number() ||
                !item.contains("max") || !item["max"].is_number())
            {
               outError = "knob missing numeric min/max";
               return false;
            }
            k.lo = item["min"].get<double>();
            k.hi = item["max"].get<double>();
            if (!(k.hi > k.lo))
            {
               outError = "knob max must be > min for " + k.param;
               return false;
            }
            if (item.contains("init") && item["init"].is_number())
               k.init = item["init"].get<double>();
            if (item.contains("log") && item["log"].is_boolean())
            {
               k.logScale = item["log"].get<bool>();
               k.logScaleExplicit = true;
            }
            outKnobs.push_back(std::move(k));
         }
         return true;
      }

      AudioOptimizer::MetricTarget ParseMetricTarget(const json& obj)
      {
         AudioOptimizer::MetricTarget t;
         auto grab = [&](const char* key, double& dst) {
            if (obj.contains(key) && obj[key].is_number())
               dst = obj[key].get<double>();
         };
         grab("integrated_lufs", t.integratedLufs);
         grab("spectral_centroid_hz", t.spectralCentroidHz);
         grab("spectral_tilt_db_per_oct", t.spectralTiltDbPerOct);
         grab("spectral_flatness", t.spectralFlatness);
         grab("crest_factor_db", t.crestFactorDb);
         grab("stereo_correlation", t.stereoCorrelation);
         grab("low_end_correlation", t.lowEndCorrelation);
         grab("sub_db", t.subDb);
         grab("low_db", t.lowDb);
         grab("low_mid_db", t.lowMidDb);
         grab("mid_db", t.midDb);
         grab("high_mid_db", t.highMidDb);
         grab("air_db", t.airDb);
         if (obj.contains("mix_bands_db") && obj["mix_bands_db"].is_object())
         {
            const json& mb = obj["mix_bands_db"];
            auto grabMb = [&](const char* key, double& dst) {
               if (mb.contains(key) && mb[key].is_number())
                  dst = mb[key].get<double>();
            };
            grabMb("sub", t.subDb);
            grabMb("low", t.lowDb);
            grabMb("low_mid", t.lowMidDb);
            grabMb("mid", t.midDb);
            grabMb("high_mid", t.highMidDb);
            grabMb("air", t.airDb);
         }
         return t;
      }

      AudioSummary::Result AnalyzeStereo(const std::vector<float>& L,
                                         const std::vector<float>& R,
                                         double sampleRate,
                                         const std::string& diagnosticPng,
                                         std::string& outPngError)
      {
         const bool wantPng = !diagnosticPng.empty();
         AudioSummary::Analyzer analyzer(sampleRate, wantPng);
         const int total = (int)std::min(L.size(), R.size());
         constexpr int kChunk = 1024;
         for (int pos = 0; pos < total; pos += kChunk)
         {
            const int n = std::min(kChunk, total - pos);
            analyzer.Push(L.data() + pos, R.data() + pos, n);
         }
         const AudioSummary::Result res = analyzer.Finish();
         if (wantPng)
         {
            EnsureParentDir(diagnosticPng);
            analyzer.WriteDiagnosticPng(diagnosticPng, res, outPngError);
         }
         return res;
      }

      FILE* gJsonOut = nullptr;

      void EmitResponse(const json& resp)
      {
         FILE* out = gJsonOut ? gJsonOut : stdout;
         const std::string line = resp.dump();
         std::fwrite(line.data(), 1, line.size(), out);
         std::fputc('\n', out);
         std::fflush(out);
      }

      json ErrorResponse(const std::string& msg)
      {
         return json{
            { "ok", false },
            { "error", msg },
            { "attribution", json::parse(Provenance::AttributionJson(), nullptr, false) }
         };
      }

      json HandleRenderSummary(const json& req)
      {
         const auto t0 = std::chrono::steady_clock::now();
         Patch::Data data;
         std::string rawText, err;
         if (!LoadPatchFromRequest(req, data, rawText, err))
            return ErrorResponse(err);

         std::vector<DaemonKnobOverride> overrides;
         if (!ParseOverrides(req, overrides, err))
            return ErrorResponse(err);
         if (!overrides.empty() && !ApplyDaemonOverrides(data, overrides, err))
            return ErrorResponse(err);

         const double sampleRate = req.value("sample_rate", 48000.0);
         const double startSec = std::max(0.0, req.value("start", 0.0));
         const double durationSec = std::max(0.05, req.value("duration", 2.0));
         const double bpm = req.value("bpm", 0.0);
         const std::string outputRef = req.value("output", std::string());
         const std::string wavPath = req.value("wav_path", std::string());
         const std::string diagPng = req.value("diagnostic_png", std::string());

         std::vector<float> L, R;
         if (!RenderPatchOffline(data, outputRef, sampleRate, startSec, durationSec, bpm, L, R, err))
            return ErrorResponse(err);

         std::string pngErr;
         const AudioSummary::Result summary = AnalyzeStereo(L, R, sampleRate, diagPng, pngErr);
         if (!diagPng.empty() && !pngErr.empty())
            return ErrorResponse(pngErr);

         if (!wavPath.empty() && !WriteStereoWav(wavPath, L, R, sampleRate, err))
            return ErrorResponse(err);

         const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - t0)
                                   .count();
         json resp = {
            { "ok", true },
            { "mode", "render_summary" },
            { "elapsed_ms", elapsedMs },
            { "audio_summary", json::parse(AudioSummary::ToJson(summary, true), nullptr, false) },
            { "attribution", json::parse(Provenance::AttributionJson(), nullptr, false) }
         };
         if (!wavPath.empty())
            resp["wav_path"] = wavPath;
         if (!diagPng.empty())
            resp["diagnostic_png"] = diagPng;
         return resp;
      }

      json HandleOptimize(const json& req)
      {
         const auto t0 = std::chrono::steady_clock::now();
         Patch::Data baseData;
         std::string rawText, err;
         if (!LoadPatchFromRequest(req, baseData, rawText, err))
            return ErrorResponse(err);

         std::vector<AudioOptimizer::KnobSpec> knobs;
         if (!ParseKnobs(req, knobs, err))
            return ErrorResponse(err);

         // Validate every knob targets a real node in the patch and read current param as default init.
         for (AudioOptimizer::KnobSpec& k : knobs)
         {
            const int resolved = ResolveNodeIndex(baseData, k.node, k.nodeRef);
            if (resolved < 0)
               return ErrorResponse("knob node not found: " + (k.nodeRef.empty() ? std::to_string(k.node) : k.nodeRef));
            k.node = resolved;
            if (!std::isfinite(k.init))
            {
               for (const Patch::NodeRecord& nr : baseData.nodes)
               {
                  if (nr.index != resolved)
                     continue;
                  for (const auto& kv : nr.params)
                  {
                     if (ParamKeyMatches(kv.first, k.param))
                     {
                        char* end = nullptr;
                        const double parsed = std::strtod(kv.second.c_str(), &end);
                        if (end != kv.second.c_str())
                           k.init = parsed;
                        break;
                     }
                  }
               }
            }
         }

         const double sampleRate = std::clamp(req.value("sample_rate", 48000.0), 8000.0, 384000.0);
         const double startSec = std::max(0.0, req.value("start", 0.0));
         const double durationSec = std::max(0.05, req.value("duration", 2.0));
         const double bpm = req.value("bpm", 0.0);
         const int iterations = std::clamp(req.value("iterations", 30), 1, 200);
         const std::string outputRef = req.value("output", std::string());
         const std::string targetWav = req.value("target_wav", std::string());
         const std::string outWav = req.value("out_wav", std::string());
         const std::string diagPng = req.value("diagnostic_png", std::string());
         const std::string outPatch = req.value("out_patch", std::string());

         std::vector<float> tgtL, tgtR;
         const bool useWav = !targetWav.empty();
         if (useWav)
         {
            if (!AudioOptimizer::LoadTargetWav(targetWav, sampleRate, tgtL, tgtR, err))
               return ErrorResponse(err);
         }

         AudioOptimizer::MetricTarget metricTarget;
         const bool useMetrics = req.contains("target_metrics") && req["target_metrics"].is_object();
         if (useMetrics)
            metricTarget = ParseMetricTarget(req["target_metrics"]);

         if (!useWav && !(useMetrics && metricTarget.HasAny()))
            return ErrorResponse("optimize requires target_wav or non-empty target_metrics");

         // Cap render duration to target wav length when matching a shorter WAV (unless caller forced it).
         double effectiveDuration = durationSec;
         if (useWav && !req.contains("duration"))
            effectiveDuration = std::max(0.05, (double)tgtL.size() / sampleRate);

         std::vector<float> scratchL, scratchR;
         std::vector<DaemonKnobOverride> trialOverrides(knobs.size());
         for (size_t i = 0; i < knobs.size(); i++)
         {
            trialOverrides[i].node = knobs[i].node;
            trialOverrides[i].nodeRef = knobs[i].nodeRef;
            trialOverrides[i].param = knobs[i].param;
         }

         auto evalFn = [&](const std::vector<double>& values) -> double {
            for (size_t i = 0; i < knobs.size(); i++)
               trialOverrides[i].value = values[i];
            Patch::Data candidate = baseData;
            std::string ovErr;
            if (!ApplyDaemonOverrides(candidate, trialOverrides, ovErr))
               return 1000.0;
            std::string renErr;
            if (!RenderPatchOffline(candidate, outputRef, sampleRate, startSec, effectiveDuration, bpm,
                                    scratchL, scratchR, renErr))
               return 1000.0;
            double loss = 0.0;
            if (useWav)
            {
               loss += AudioOptimizer::MrStftLoss(scratchL.data(), scratchR.data(), (int)scratchL.size(),
                                                  tgtL.data(), tgtR.data(), (int)tgtL.size(), sampleRate);
            }
            if (useMetrics && metricTarget.HasAny())
            {
               std::string unusedPngErr;
               const AudioSummary::Result s = AnalyzeStereo(scratchL, scratchR, sampleRate, std::string(), unusedPngErr);
               loss += AudioOptimizer::MetricTargetLoss(s, metricTarget);
            }
            return loss;
         };

         const AudioOptimizer::OptimizeResult opt =
            AudioOptimizer::OptimizeBlackBox(knobs, iterations, evalFn);

         // Re-render winning knob configuration once for full AudioSummary + optional outputs.
         std::vector<DaemonKnobOverride> bestOverrides(knobs.size());
         json bestKnobsJson = json::array();
         for (size_t i = 0; i < knobs.size(); i++)
         {
            bestOverrides[i].node = knobs[i].node;
            bestOverrides[i].nodeRef = knobs[i].nodeRef;
            bestOverrides[i].param = knobs[i].param;
            bestOverrides[i].value = opt.bestValues[i];
            bestKnobsJson.push_back({
               { "node", knobs[i].node },
               { "param", knobs[i].param },
               { "value", opt.bestValues[i] }
            });
         }

         Patch::Data bestData = baseData;
         if (!ApplyDaemonOverrides(bestData, bestOverrides, err))
            return ErrorResponse(err);

         std::vector<float> bestL, bestR;
         if (!RenderPatchOffline(bestData, outputRef, sampleRate, startSec, effectiveDuration, bpm,
                                 bestL, bestR, err))
            return ErrorResponse(err);

         std::string pngErr;
         const AudioSummary::Result bestSummary = AnalyzeStereo(bestL, bestR, sampleRate, diagPng, pngErr);
         if (!diagPng.empty() && !pngErr.empty())
            return ErrorResponse(pngErr);

         if (!outWav.empty() && !WriteStereoWav(outWav, bestL, bestR, sampleRate, err))
            return ErrorResponse(err);

         if (!outPatch.empty())
         {
            const std::string updatedText = ApplyOverridesToPatchText(rawText, bestData, bestOverrides);
            if (!WriteFileText(outPatch, updatedText, err))
               return ErrorResponse(err);
         }

         const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - t0)
                                   .count();

         json resp = {
            { "ok", true },
            { "mode", "optimize" },
            { "elapsed_ms", elapsedMs },
            { "evaluations", opt.evaluations },
            { "initial_loss", opt.initialLoss },
            { "best_loss", opt.bestLoss },
            { "improvement_ratio", opt.improvementRatio },
            { "best_knobs", bestKnobsJson },
            { "audio_summary", json::parse(AudioSummary::ToJson(bestSummary, true), nullptr, false) },
            { "attribution", json::parse(Provenance::AttributionJson(), nullptr, false) }
         };
         if (!outWav.empty())
            resp["out_wav"] = outWav;
         if (!diagPng.empty())
            resp["diagnostic_png"] = diagPng;
         if (!outPatch.empty())
            resp["out_patch"] = outPatch;
         return resp;
      }
   }

   bool ApplyDaemonOverrides(Patch::Data& data,
                             const std::vector<DaemonKnobOverride>& overrides,
                             std::string& outError)
   {
      for (const DaemonKnobOverride& ov : overrides)
      {
         const int idx = ResolveNodeIndex(data, ov.node, ov.nodeRef);
         if (idx < 0)
         {
            outError = "override node not found: " + (ov.nodeRef.empty() ? std::to_string(ov.node) : ov.nodeRef);
            return false;
         }
         for (Patch::NodeRecord& nr : data.nodes)
         {
            if (nr.index != idx)
               continue;
            bool updated = false;
            for (auto& kv : nr.params)
            {
               if (ParamKeyMatches(kv.first, ov.param))
               {
                  kv.second = FormatParamForKey(kv.first, ov.value);
                  updated = true;
                  break;
               }
            }
            if (!updated)
               nr.params.emplace_back("f " + ov.param, FormatParamValue(ov.value));
            break;
         }
      }
      return true;
   }

   std::string ApplyOverridesToPatchText(const std::string& patchText,
                                         const Patch::Data& resolvedPatch,
                                         const std::vector<DaemonKnobOverride>& overrides)
   {
      if (overrides.empty())
         return patchText;

      struct ResolvedOv
      {
         int node = -1;
         std::string param;
         std::string valStr;
         bool applied = false;
      };
      std::vector<ResolvedOv> list;
      list.reserve(overrides.size());
      for (const auto& ov : overrides)
      {
         const int idx = ResolveNodeIndex(resolvedPatch, ov.node, ov.nodeRef);
         if (idx >= 0)
            list.push_back({ idx, ov.param, FormatParamValue(ov.value), false });
      }
      if (list.empty())
         return patchText;

      std::istringstream in(patchText);
      std::ostringstream out;
      std::string line;
      int currentNode = -1;
      bool firstLine = true;

      while (std::getline(in, line))
      {
         if (!firstLine)
            out << '\n';
         firstLine = false;

         // Trim leading whitespace for directive matching
         const size_t start = line.find_first_not_of(" \t\r");
         if (start == std::string::npos)
         {
            out << line;
            continue;
         }
         const std::string trimmed = line.substr(start);
         if (trimmed.rfind("node ", 0) == 0)
         {
            std::istringstream ls(trimmed);
            std::string tok;
            int idx = -1;
            if ((ls >> tok >> idx))
               currentNode = idx;
            out << line;
            continue;
         }
         if (currentNode >= 0 && (trimmed == "end" || trimmed == "end\r"))
         {
            for (ResolvedOv& r : list)
            {
               if (r.node == currentNode && !r.applied)
               {
                  out << "  f " << r.param << ' ' << r.valStr << '\n';
                  r.applied = true;
               }
            }
            currentNode = -1;
            out << line;
            continue;
         }
         if (currentNode >= 0)
         {
            std::istringstream ls(trimmed);
            std::string tag, name;
            if ((ls >> tag >> name) && (tag == "f" || tag == "i" || tag == "b" || tag == "s"))
            {
               bool replaced = false;
               for (ResolvedOv& r : list)
               {
                  if (r.node == currentNode && r.param == name)
                  {
                     std::string formatted = r.valStr;
                     if (tag == "i")
                        formatted = std::to_string((long long)std::llround(std::strtod(r.valStr.c_str(), nullptr)));
                     else if (tag == "b")
                        formatted = (std::strtod(r.valStr.c_str(), nullptr) >= 0.5) ? "1" : "0";
                     out << line.substr(0, start) << tag << ' ' << name << ' ' << formatted;
                     r.applied = true;
                     replaced = true;
                     break;
                  }
               }
               if (replaced)
                  continue;
            }
         }
         out << line;
      }
      if (!patchText.empty() && patchText.back() == '\n')
         out << '\n';
      return out.str();
   }

   bool RenderPatchOffline(const Patch::Data& baseData,
                           const std::string& outputRef,
                           double sampleRate,
                           double startSec,
                           double durationSec,
                           double bpmOverride,
                           std::vector<float>& outL,
                           std::vector<float>& outR,
                           std::string& outError)
   {
      outL.clear();
      outR.clear();
      Patch::Data data = baseData;
      if (bpmOverride > 0.0)
         data.transport.bpm = (float)bpmOverride;

      // Determine sink node(s) (Audio Out / Output / Spatial Mixer) and tap their producers.
      int wantedIdx = -1;
      if (!outputRef.empty())
      {
         char* end = nullptr;
         const long v = std::strtol(outputRef.c_str(), &end, 10);
         const int parsed = (end != outputRef.c_str() && *end == '\0') ? (int)v : -1;
         wantedIdx = ResolveNodeIndex(data, parsed, outputRef);
         if (wantedIdx < 0)
         {
            outError = "output node not found: " + outputRef;
            return false;
         }
      }

      std::vector<Patch::CableRecord> sinkCables;
      int maxNodeIdx = 0;
      for (const Patch::NodeRecord& nr : data.nodes)
      {
         maxNodeIdx = std::max(maxNodeIdx, nr.index);
         const bool isSink = (wantedIdx >= 0) ? (nr.index == wantedIdx) : IsAudioSinkType(nr.typeName);
         if (!isSink)
            continue;
         for (const Patch::CableRecord& c : data.audio)
            if (c.dstIndex == nr.index)
               sinkCables.push_back(c);
      }

      int tapIndex = -1;
      if (sinkCables.size() == 1 && sinkCables[0].srcOutput == 0)
      {
         tapIndex = sinkCables[0].srcIndex;
      }
      else if (!sinkCables.empty())
      {
         // Multiple cables (or non-zero output slot): sum through a synthetic Mixer node.
         const int mixIdx = maxNodeIdx + 1;
         Patch::NodeRecord mixRec;
         mixRec.index = mixIdx;
         mixRec.category = "Utility";
         mixRec.typeName = "Mixer";
         mixRec.params.emplace_back("numChannels", std::to_string(std::max(2, (int)sinkCables.size())));
         data.nodes.push_back(std::move(mixRec));
         for (size_t i = 0; i < sinkCables.size(); i++)
         {
            Patch::CableRecord c;
            c.dstIndex = mixIdx;
            c.dstSlot = (int)i;
            c.srcIndex = sinkCables[i].srcIndex;
            c.srcOutput = sinkCables[i].srcOutput;
            data.audio.push_back(c);
         }
         tapIndex = mixIdx;
      }
      else if (wantedIdx >= 0)
      {
         // Caller explicitly named a producer node directly.
         tapIndex = wantedIdx;
      }
      else
      {
         outError = "no audio reaches an Audio Out, Output, or Spatial Mixer node";
         return false;
      }

      OfflineGraph graph;
      if (!graph.Build(data, tapIndex))
      {
         outError = graph.Error().empty() ? "OfflineGraph::Build failed" : graph.Error();
         return false;
      }
      if (!graph.Prepare(sampleRate))
      {
         outError = graph.Error().empty() ? "OfflineGraph::Prepare failed" : graph.Error();
         return false;
      }

      const int startFrames = (int)std::llround(std::max(0.0, startSec) * sampleRate);
      const int durFrames = std::max(1, (int)std::llround(std::max(0.01, durationSec) * sampleRate));
      const int totalFrames = startFrames + durFrames;

      std::vector<float> fullL, fullR;
      if (!graph.Render(totalFrames, fullL, fullR))
      {
         outError = "OfflineGraph::Render failed";
         return false;
      }

      if (startFrames == 0)
      {
         outL = std::move(fullL);
         outR = std::move(fullR);
      }
      else
      {
         outL.assign(fullL.begin() + startFrames, fullL.end());
         outR.assign(fullR.begin() + startFrames, fullR.end());
      }
      return true;
   }

   int RunAudioDaemon()
   {
      // Ensure line-buffered stderr for diagnostics and isolate the NDJSON stdout
      // pipe so stray printf/std::cout calls inside nodes or third-party code
      // can never corrupt protocol responses.
      std::setvbuf(stderr, nullptr, _IOLBF, 0);
#ifndef _WIN32
      const int savedFd = ::dup(STDOUT_FILENO);
      if (savedFd >= 0)
      {
         gJsonOut = ::fdopen(savedFd, "wb");
         ::dup2(STDERR_FILENO, STDOUT_FILENO);
      }
#endif
      std::string line;
      while (std::getline(std::cin, line))
      {
         if (line.empty())
            continue;
         // Trim trailing CR
         if (!line.empty() && line.back() == '\r')
            line.pop_back();
         if (line.empty())
            continue;

         json req;
         try
         {
            req = json::parse(line);
         }
         catch (const std::exception& e)
         {
            EmitResponse(ErrorResponse(std::string("invalid JSON: ") + e.what()));
            continue;
         }

         if (!req.is_object() || !req.contains("op") || !req["op"].is_string())
         {
            EmitResponse(ErrorResponse("request must be a JSON object with string field 'op'"));
            continue;
         }

         const std::string op = req["op"].get<std::string>();
         if (op == "ping")
         {
            EmitResponse({
               { "ok", true },
               { "mode", "audio-daemon" }
            });
         }
         else if (op == "quit")
         {
            EmitResponse({
               { "ok", true },
               { "bye", true }
            });
            return 0;
         }
         else if (op == "render_summary")
         {
            EmitResponse(HandleRenderSummary(req));
         }
         else if (op == "optimize")
         {
            EmitResponse(HandleOptimize(req));
         }
         else
         {
            EmitResponse(ErrorResponse("unknown op: " + op));
         }
      }
      return 0;
   }
}
