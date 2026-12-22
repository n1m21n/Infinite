#pragma once

#include <string>
#include <vector>

namespace Patch
{
   struct Data;
}

namespace app
{
   struct DaemonKnobOverride
   {
      int node = -1;
      std::string nodeRef; // optional string node id or index string
      std::string param;
      double value = 0.0;
   };

   // Applies param overrides to a parsed Patch::Data in memory (no disk I/O).
   bool ApplyDaemonOverrides(Patch::Data& data,
                             const std::vector<DaemonKnobOverride>& overrides,
                             std::string& outError);

   // Updates or inserts knob param lines inside a raw `.inf` patch string while
   // preserving formatting, comments, expressions, and modulation lines.
   std::string ApplyOverridesToPatchText(const std::string& patchText,
                                         const Patch::Data& resolvedPatch,
                                         const std::vector<DaemonKnobOverride>& overrides);

   // Runs a single headless offline audio render of `data` via OfflineGraph.
   // Resolves the audio producer feeding `Audio Out` / `Output` / `Spatial Mixer`
   // (synthesizing a temporary Mixer node if multiple cables feed the sink).
   bool RenderPatchOffline(const Patch::Data& baseData,
                           const std::string& outputRef,
                           double sampleRate,
                           double startSec,
                           double durationSec,
                           double bpmOverride,
                           std::vector<float>& outL,
                           std::vector<float>& outR,
                           std::string& outError);

   // Persistent NDJSON headless audio render & optimization daemon loop.
   // Reads one JSON command per line from stdin and flushes one JSON response per
   // line to stdout (all diagnostics go to stderr). Exits cleanly on EOF or quit.
   int RunAudioDaemon();
}
