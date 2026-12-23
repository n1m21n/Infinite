#pragma once

#include <string>
#include <vector>

// =========================================================================
// HeadlessJob - the command-line "run one job and exit" modes:
//
//   Infinite --render <patch.inf> <out.(mp4|mov)> [--start S] [--duration S]
//            [--fps N] [--output <index|name>] [--sample-rate HZ] [--no-audio]
//            [--json <file>] [--timeout S] [--lenient]
//   Infinite --frame  <patch.inf> <T | T1,T2,...> <out.png | out_dir/>
//            [--contact-sheet <sheet.png>] [--fps N] [--output <index|name>]
//            [--sample-rate HZ] [--json <file>] [--lenient] [--repeat N]
//   --repeat N (--frame, out_dir only): render the same times N times in this one process, reloading the patch between passes, into out_dir/pass1 .. passN (tools/determinism-check.py --in-process).
//   Infinite --frames-dir <patch.inf> <out_dir> --duration S [--start S] [--fps N] [--alpha]
//            [--node <index[:output]>] [--output <index>] [--set <node>.<param>=<value>]... [--json <file>] [--lenient]
//            [--size WxH] [--depth 8|16] [--png-level 0..9]
//   --bpm <N> overrides the patch tempo in --render, --frame, --frames-dir and --audio-summary.
//   --timeline (--audio-summary): play the arrangement's audio lanes (Timeline audio mode) instead of the canvas Audio Outs.
//   --timeline (--render): render the arrangement exactly as the Timeline's Render dialog does, with its saved render
//            settings (range, size, fps) as the defaults; --start/--duration, --size and --fps override them.
//            out.mp4/.mov = video lanes + audio lanes; out.wav = the audio lanes only.
//   --plugin-params (--render, --audio-summary): the status's "plugins" block also lists every loaded plugin's parameters with their real ranges.
//   --batch <list> (--audio-summary): after the first job, each line "patch<TAB>out.json[<TAB>out.wav]" is measured in this one
//            process (the app starts once); every out.json then carries its own "plugins" block. One status line at the end.
//   --batch <list> (--frame): each line "patch<TAB>out.png|out_dir/" renders the same times in this one process;
//            each job also writes <out>.json (its frame_stats, or its errors) and a job that fails skips to the next line.
//            After the two paths a line may carry its own <key>=<value> columns, so one list holds a whole film:
//            times=0.5,1 | frames=24-71 (first-last, counted at fps) | preview (start, middle and last frame), fps=24, size=WxH,
//            render-size=WxH, start=S and duration=S (the shot's range for preview), node=, output=, set=<node>.<param>=<value>
//            (repeatable), clean (drop the --set list of the command line). What a line leaves out comes from the command line.
//            Every job runs on one warm 3D engine: shaders, ray trees and pictures that did not change are used again.
//   <T> of --frame also takes frames:A-B and preview.
//   --render-size WxH (--frame, --frames-dir): the 3D nodes of that shape render at this size, unlike --size, which rescales.
//   --serve (--frame --batch): a warm session. After the list runs out, keep reading lines appended to it and render each
//            in this same process (GPU, shaders and caches stay up); a line "quit" ends it. --timeout is the session's life.
//   --size WxH rescales --frame / --frames-dir / --render --node output; --codec h264|prores4444 is for --render; --render --node tapped-node video needs --duration.
//   --set also applies to --render, --frame and --audio-summary.
//   --geometry <file.jsonl> (--frame, --frames-dir, with --node on a 3D node): one JSON line per exported time with that
//            node's world-space vertices ("v", flat x,y,z), its triangles ("i", first line only) and its point cloud ("p");
//            a node with no image skips the PNG. Used by tools/blender-ab physics cases to score motion.
//   Infinite --audio-summary <patch.inf> <out.json> [--start S] [--duration S]
//            [--wav <out.wav>] [--diagnostic-png <out.png>] [--notes <events.json> --note-map <map.json>]
//            [--stems <id>,<id> --stems-dir <dir>] [--output <index>] [--fps N] [--sample-rate HZ]
//            [--json <file>] [--timeout S] [--lenient]
//   Infinite --canonicalize <in.inf> <out.inf> [--keep-ids] [--lenient] [--json <file>]
//   Infinite --audio-daemon
//            persistent headless NDJSON audio render & optimization daemon on stdin/stdout
//   Infinite --explain <patch.inf> [--json] [--all] [--lenient]
//   Infinite --edit <patch.inf> <calls.json> <out.inf> [--lenient] [--json <file>]
//            loads the patch, runs the calls (a JSON array of {method, params}, or {"calls":[...]}) as one batch
//            through the same RPC the app's agents use, writes the edited patch to out.inf and reports each
//            call's result and a check of the result. Nothing is written when a call fails.
//   Infinite --pack <patch.inf> <folder/> [--json <file>]
//            copies the patch and every file it reads (models with their buffers and pictures, HDRIs, images, video,
//            samples, IES, LUTs, pictures placed in a 2D View) into the folder and writes relative paths, so the folder
//            renders the same on another machine. No window, no GPU. Missing files are errors.
//   --range A-B (--frames-dir): frames A to B of the film, both ends included, instead of --start/--duration. Files keep
//            the film's own frame numbers, so machines that render different ranges can write into one folder.
//   --finish-script <program> (--frames-dir): once every picture and frames.json are written, runs <program> <folder>.
//            It may change the pictures in place; the job fails when it does.
//   Infinite --version --json
//
// Argument parsing, the status JSON and the exit-code table live here with no
// GL/ImGui dependency so they can be unit tested; main.cpp owns the job itself
// (docs/fix-briefs/headless-engine.md, block 1).
// =========================================================================

namespace Headless
{
   enum class Mode
   {
      None,
      Render,
      Frame,
      Frames,
      Version,
      Describe,
      Validate,
      Canonicalize,
      Explain,
      AudioSummary,
      AudioDaemon,
      Edit,
      Pack,
   };

   struct Job
   {
      Mode mode = Mode::None;
      std::string patch;
      std::string calls;         // --edit: the JSON file of calls
      std::string cwd;           // the caller's working directory (Cocoa moves a bundled app, so relative paths are pinned to this)
      std::string out;           // file for --render, file or directory for --frame, .json for --audio-summary
      std::string wavPath;       // --audio-summary --wav: the measured samples, as a file
      std::string diagnosticPng; // --audio-summary --diagnostic-png: composite perceptual diagnostic PNG
      std::string batch;         // --audio-summary / --frame --batch: more jobs, one "patch\tout[\tout.wav]" per line
      bool serve = false;        // --frame --batch --serve: keep reading the list until a "quit" line; --edit --serve: a warm session
      std::string replay;        // --edit --serve --replay: a session log whose commands run again first
      double idleSec = 1800.0;   // --edit --serve --idle: leave after this long without a request
      std::string notes;         // --audio-summary --notes: film events as JSON, injected as note-ons
      std::string noteMap;       // --note-map: event type -> note target (R471 7.5)
      std::string stemsDir;      // --stems-dir: where the per-node WAVs go
      std::vector<std::string> stems; // --stems <id>,<id>: one sample-aligned WAV per node's own audio output
      int repeat = 1;            // --frame --repeat N: N passes in one process, patch reloaded between them
      std::string contactSheet;  // --frame --contact-sheet: every requested time on one PNG
      std::string output;        // --output: node index or name; empty = the only Output
      std::string node;          // --node <index[:output]>: tap this node's image instead of an Output's
      std::string geometry;      // --geometry <file.jsonl>: per-time dump of the --node's geometry
      std::vector<std::string> sets; // --set <node>.<param>=<value>, repeatable; applied after load, before the first frame
      bool alpha = false;        // --frames-dir --alpha: write straight alpha instead of opaque PNGs
      int sizeW = 0, sizeH = 0;  // --size WxH: rescale the captured image (0 = the node's own size)
      int renderW = 0, renderH = 0; // --render-size WxH: what the 3D nodes of the same shape render at (0 = their own size)
      long long frameFrom = -1, frameTo = -1; // --frame frames:A-B and --frames-dir --range A-B, both ends included; -1 = use `times`
      bool preview = false;      // --frame preview: the first, middle and last frame of the shot
      int depth = 8;             // --depth 8|16: PNG bit depth; 16 needs a float source texture
      int pngLevel = -1;         // --png-level 0..9: zlib level (-1 = the fast default)
      double bpm = 0.0;          // --bpm: overrides the patch's tempo for this run (0 = keep it)
      std::string codec;         // --codec h264|prores4444 (--render); prores4444 = alpha .mov, macOS only (E_UNSUPPORTED_CODEC elsewhere)
      std::string jsonPath;      // --json
      std::vector<double> times; // --frame timestamps, seconds, ascending
      std::string finishScript;  // --frames-dir: a program of the caller's that gets the finished folder
      double start = 0.0;        // --render range start, seconds
      double duration = -1.0;    // <= 0: use the Output's own duration (--audio-summary: 10 s without one)
      int fps = 30;
      bool fpsGiven = false;     // --fps was passed (--render --timeline otherwise takes the arrangement's fps)
      double sampleRate = 48000.0;
      bool noAudio = false;
      bool timeline = false;     // --audio-summary / --render --timeline: the arrangement, not the canvas
      bool pluginState = false;  // --plugin-state: each loaded plugin's saved state (base64), a template for splicing presets in
      bool pluginParams = false; // --plugin-params: list each loaded plugin's parameters (address, name, real min/max/default, unit)
      std::string describeType; // --describe <type>, empty = every type
      bool forRender = false;    // --validate --for-render: a missing Output is an error
      bool json = false; // --version --json
      // --lenient: warnings stay warnings. Without it every CLI mode is strict
      // and a warning the schema pass raised is promoted to an error (exit 3).
      bool lenient = false;
      bool explainJson = false; // --explain --json: the graph as JSON instead of text
      bool explainAll = false;  // --explain --all: list parameters left at their default too
      bool keepIds = false; // --canonicalize --keep-ids: leave `id <word>` lines in
      double timeoutSec = 600.0;
   };

   // Every message the tool can emit carries one of these codes. The exit code
   // is derived from the FIRST error, see ExitCodeFor.
   struct Issue
   {
      std::string code; // E_* / W_*
      std::string message;
      int line = 0;     // patch line, 0 = none
      int node = -1;    // node index, -1 = none
      std::string hint; // what to change, may be empty
      bool promoted = false; // a W_ warning that strict mode turned into an error
   };

   struct Status
   {
      bool ok = false;
      std::string mode;
      std::string patch;
      std::string out;
      long long frames = 0;
      int fps = 0;
      int width = 0;
      int height = 0;
      double audioSampleRate = 0.0;
      long long audioFrames = 0;
      long long elapsedMs = 0;
      std::string stdoutText; // printed before the status line (--explain)
      std::string statusText; // the Output's RecordStatus, when there is one
      std::vector<std::string> files; // every file written
      std::vector<std::string> extraJson; // pre-rendered `"key":value` fragments
      std::vector<Issue> warnings;
      std::vector<Issue> errors;
   };

   // True when argv names one of the job modes. On a malformed command line
   // returns true too, with `usageError` set (exit code 2); returns false for
   // an ordinary interactive launch (argv[1] is a patch path, a fixture flag,
   // or nothing).
   bool ParseArgs(int argc, char** argv, Job& job, std::string& usageError);

   // Warnings that describe a patch that still means what it says (a node that
   // reaches no output, no Output in a non-render check, a rounded duration).
   // Everything else is a sign the file does not do what its author wrote, so
   // strict mode refuses it.
   bool IsAdvisory(const std::string& code);
   // Strict mode: moves every non-advisory warning into `errors`, keeping its
   // W_ code and marking it promoted. Advisory ones stay in `warnings`.
   void PromoteWarnings(std::vector<Issue>& warnings, std::vector<Issue>& errors);

   // 0 ok, 2 usage, 3 patch load/validation, 4 refused (live source),
   // 5 render/encode failure, 6 timeout.
   int ExitCodeFor(const Status& status);

   std::string JsonEscape(const std::string& s);
   std::string StatusToJson(const Status& status);
   // Prints StatusToJson as the LAST line on stdout and, when the job has a
   // --json path, writes it there too. Returns the exit code.
   int Emit(const Job& job, const Status& status);

   // What --frame renders: a list of seconds, "frames:A-B" or "preview". False when it is none of them.
   bool ParseWhen(const std::string& text, Job& job);
   // Fills job.times from a frame range or a preview, now that the fps and the shot's length are known.
   void ResolveTimes(Job& job, double shotSeconds);
   // One "<key>=<value>" column of a --batch line, put on `job`. False with `error` set when it means nothing.
   bool ApplyJobOption(Job& job, const std::string& column, std::string& error);

   // "0.5,1,2.25" -> {0.5, 1, 2.25}; false on any non-number or negative value.
   bool ParseTimes(const std::string& list, std::vector<double>& out);

   // True when an .mp4/.mov has a top-level 'moov' box - the index an encoder
   // writes last. A file without one has a plausible size but no player can
   // open it, so a render only reports ok once this holds.
   bool MovieHasIndex(const std::string& path);
}
