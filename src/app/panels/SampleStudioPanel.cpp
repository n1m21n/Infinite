// Sample studio: a sample and slice editor docked bottom or top, like the Timeline (SAMPLE-STUDIO-DESIGN.md,
// docs/plans/sample-studio/SLICE-EDITOR.md). The source is a generated take or any audio file (open, or drop it on
// the panel). The waveform zooms and scrolls (overview strip, ruler in bars, seconds or samples, sample dots at deep
// zoom); markers cut it into slices, each with its own colour, name, gain, pan, pitch, stretch, length, fades,
// transient and decay shaping, compressor, filter, reverse, mute and solo (SliceSet). The inspector on the right
// edits the selected slices, or the whole sample when none is selected. The edit renders off the main thread
// (SliceRender) and plays on the global transport through StudioLoopPlayer; play hands audio to the Studio, which
// bypasses the canvas the way Timeline audio does. Editing here never touches the canvas: the result leaves as a
// node (Sampler, Slicer with these slices, one Sampler per slice, ...) or as files. The Studio's work is saved in
// the patch (`studio` lines) and has its own undo while the pointer is over the waveform.
// The engine is a private Generate Samples node (never in the graph, never cooked): a take made here and one made
// on the node are the same sound for the same recipe. Snap to scale re-renders the take's own seed pinned.
#include "app/frame/CanvasLink.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/ColourChip.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/Keymap.h"
#include "app/AppShared.h"
#include "app/graph/GenerateSamplesNode.h"
#include "app/graph/LearningLog.h"
#include "app/graph/NodeClipboard.h"
#include "app/graph/SampleStyles.h"
#include "app/ui/design/UiDensity.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/components/TimeRuler.h"
#include "app/ui/design/components/ToolCursor.h"
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/components/ActionButton.h"
#include "app/ui/design/components/ChipButton.h"
#include "app/ui/design/components/DialogParts.h"
#include "app/ui/design/components/DropdownField.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/ui/design/components/SectionCard.h"
#include "audio/AudioEngine.h"
#include "audio/AudioFileWriter.h"
#include "audio/MusicTime.h"
#include "audio/SliceRender.h"
#include "audio/SliceSet.h"
#include "audio/dsp/SlicerDsp.h"
#include "core/Patch.h"
#include "core/Transport.h"
#include "nodes/GrainMolderNode.h"
#include "nodes/GranularNode.h"
#include "nodes/MolderNode.h"
#include "nodes/PaulStretchNode.h"
#include "platform/Platform.h"
#include "plugin/engine/HostAudio.h"
#include "nodes/SamplerNode.h"
#include "nodes/SlicerNode.h"
#include "platform/Platform.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/Surface.h"

namespace app
{

namespace
{
   constexpr float kMinHeight = tok::sample_studio_min_height;
   constexpr float kSettingsW = UiDensity::kInspectorW + tok::sample_studio_settings_w_ratio * tok::space_3;   // one compact strip
   constexpr double kRate = GenerateSamplesNode::kLoopRate;
   constexpr int kPaletteSize = tok::sample_studio_palette_size;
   constexpr size_t kUndoDepth = 64;
   constexpr float kOverviewH = tok::sample_studio_overview_h, kRulerH = tok::sample_studio_ruler_h, kTabH = tok::sample_studio_tab_h, kFadeHandleY = tok::sample_studio_fade_handle_y;

   ImU32 AccentU32(float alpha)
   {
      const ImVec4 a = AccentEmphasisSelected();
      return ImGui::GetColorU32(ImVec4(a.x, a.y, a.z, a.w * alpha));
   }

   using P = SampleStyles::Part;
   const P kParts[] = { P::Synths, P::Keys, P::Piano, P::Leads, P::Strings, P::Winds, P::Pads, P::Plucks, P::Textures, P::Bass, P::Drums,
                        P::Kicks, P::Snares, P::Hats, P::Toms, P::Percussion, P::Fx, P::Foley };
   const int kBars[] = { 1, 2, 4, 8 };

   // A generated source: the recipe it was made from, so a saved patch can make it again.
   struct TakeInfo
   {
      SampleStyles::Recipe recipe; // as made: the seed it landed on
      int card = 0;                // style index (SampleStyles::At)
   };

   // What undo restores: the source and the edit on it.
   struct Snapshot
   {
      std::shared_ptr<const SourceAudio> src;
      std::string path;
      std::optional<TakeInfo> take;
      SliceSet doc;
   };

   struct RenderJob
   {
      std::atomic<bool> cancel{ false }, done{ false };
      bool ok = false;
      double tempo = 0.0; // the playback tempo, when it differs from the sample's
      SliceSet doc;       // what was rendered, so the wave can map its slices back
      std::shared_ptr<const SourceAudio> src;
      SliceRenderResult res;
      std::vector<float> playL, playR; // res stretched to `tempo` (empty: play res as it is)
   };

   // Copied slices: their audio and settings, starts relative to the copy.
   struct Clip
   {
      std::vector<float> l, r;
      std::vector<Slice> slices;
   };

   struct OnsetJob
   {
      std::atomic<bool> abort{ false }, done{ false };
      std::vector<int> onsets;
      std::vector<float> strengths;
      int64_t from = 0, to = 0;
   };

   // Min/max of the mono mix per block of frames, for drawing at any zoom without touching every frame.
   struct Mip
   {
      int block = 1;
      std::vector<float> lo, hi;
   };

   struct Studio
   {
      std::unique_ptr<GenerateSamplesNode> gen;
      // Recipe for the next Generate.
      int part = 0;   // index into kParts
      int barsIdx = 1;
      float variation = 0.5f;   // ui-audit-ok: model (analysis setting default (model value))
      bool followScale = false;
      // The source and the edit.
      std::shared_ptr<const SourceAudio> src;
      std::string path;              // file source; empty for a take
      std::optional<TakeInfo> take;  // generated source
      SliceSet doc;
      std::optional<SliceSet> pendingDoc; // a loaded patch's edit, applied once its take has been made again
      std::vector<uint16_t> sel;          // selected slice ids
      uint16_t primary = 0;               // the one the inspector shows
      std::vector<Snapshot> undo, redo;
      std::string status;                 // a line under the toolbar when something failed
      bool dropTake = false;              // a file landed while a take was rendering: the take must not replace it
      bool recording = false;             // capturing the audio input into recL/recR
      uint64_t recCursor = 0;
      std::vector<float> recL, recR;
      std::string recErr;                 // why the input is not delivering (permission, device)
      // View, in source frames.
      double viewStart = 0.0, viewLen = 1.0;
      float level = 1.0f; // vertical zoom
      int ruler = 0;      // 0 bars, 1 seconds, 2 samples
      double headFrame = -1.0;  // the playhead placed on the ruler while stopped, -1 none
      double scrubFrame = -1.0; // where a ruler drag will land
      bool snapGrid = true;
      bool settingsOpen = true;
      // Engine.
      bool busy = false, busyPinned = false;
      int busyCard = 0;
      bool dirty = false;
      std::shared_ptr<RenderJob> job;
      std::shared_ptr<SliceRenderCache> cache = std::make_shared<SliceRenderCache>();
      std::shared_ptr<const SliceRenderResult> heard; // the edit as heard, at the sample's tempo
      SliceSet heardDoc;                              // the edit `heard` was rendered from
      std::weak_ptr<const SourceAudio> heardSrc;      // ... and its source
      Mip laid256;                                    // peaks of heard->laidMono
      std::vector<float> playL, playR;                // heard at the playback tempo (empty: the same)
      double playTempo = 0.0, playTransport = 0.0;    // the tempos the last render was made for
      double renderAt = -1.0;                         // when the last render started (ImGui time)
      std::optional<Clip> clip;
      int auditions = 0; // slices sent to the preview voice (MENUALIVETEST reads it)
      std::shared_ptr<OnsetJob> onsetJob;
      int onsetMax = 16;   // ui-audit-ok: model (analysis setting default (model value))
      // An auto-slice that would replace hand-placed slices waits here for the confirm dialog.
      std::function<void()> pendingReplace;
      bool replaceConfirmed = false, openReplaceConfirm = false;
      // Interaction.
      int tool = 0;      // 0 select, 1 scissors (a click splits)
      int dragKind = -1; // 0 a slice start, 1 the end marker, 2 a fade in, 3 a fade out, 4 slices moved, 5 a slice stretched by its border (Shift)
      int dragIndex = -1;
      int dragLast = -1;      // dragKind 4: the last slice of the block moved (dragIndex the first)
      float dragX = 0.0f;     // where the press was
      bool dragMoved = false; // the pointer left the press point
      float dragY = 0.0f, dragCurve = 0.0f; // Shift-drag on a fade bends its curve
      bool dragCurveOnly = false;           // the drag started on the curve line: it only bends
      int dropAt = -1;                      // dragKind 4: the boundary the slices would land on
      int dragClick = -1;                   // the slice pressed (a click without a drag selects it alone)
      std::optional<Snapshot> dragSnap;     // pushed to undo once the drag really moves something
      std::weak_ptr<const SourceAudio> cacheFor; // the source `cache` holds renders of
      // Peaks.
      std::weak_ptr<const SourceAudio> mipFor;
      Mip mip256, mip4096;
   };

   Studio& S()
   {
      static Studio s;
      if (!s.gen)
      {
         s.gen = std::make_unique<GenerateSamplesNode>();
         s.gen->followTransport = true; // the take is made at the transport's tempo, so it sits on the grid as made
      }
      return s;
   }

   int64_t Frames() { return S().src ? S().src->Frames() : 0; }
   double Sr() { return S().src ? S().src->sr : kRate; }
   double Bpm() { return S().doc.sampleBpm > 0.0f ? (double)S().doc.sampleBpm : Transport::Instance().Tempo(); }
   double FramesPerBeat() { return Sr() * 60.0 / std::max(1.0, Bpm()); }
   // What the edit plays at: always the project's tempo.
   double TargetBpm() { return Transport::Instance().Tempo(); }

   ImU32 SliceColour(const SliceSet& d, int i, float alpha = 1.0f)
   {
      const int c = d.slices[(size_t)i].colour >= 0 ? d.slices[(size_t)i].colour : i;
      const float h = (float)(c % kPaletteSize) / (float)kPaletteSize;
      float r, g, b;
      ImGui::ColorConvertHSVtoRGB(h, tok::sample_studio_h_sat, tok::sample_studio_h_val, r, g, b);
      return ImGui::GetColorU32(ImVec4(r, g, b, alpha));
   }

   std::string SliceLabel(const SliceSet& d, int i)
   {
      return d.slices[(size_t)i].name.empty() ? std::to_string(i + 1) : d.slices[(size_t)i].name;
   }

   // ---- selection ----

   bool IsSel(uint16_t id) { return std::find(S().sel.begin(), S().sel.end(), id) != S().sel.end(); }

   void SelectOnly(int i)
   {
      Studio& s = S();
      s.sel.clear();
      if (i >= 0 && i < s.doc.Count())
      {
         s.sel.push_back(s.doc.slices[(size_t)i].id);
         s.primary = s.sel.back();
      }
   }

   // Drops ids of slices that no longer exist; keeps a primary when anything is selected.
   void PruneSelection()
   {
      Studio& s = S();
      s.sel.erase(std::remove_if(s.sel.begin(), s.sel.end(), [&](uint16_t id) { return s.doc.IndexOfId(id) < 0; }), s.sel.end());
      if (!s.sel.empty() && !IsSel(s.primary))
         s.primary = s.sel.front();
   }

   std::vector<int> SelectedIndices()
   {
      std::vector<int> out;
      for (uint16_t id : S().sel)
         if (const int i = S().doc.IndexOfId(id); i >= 0)
            out.push_back(i);
      std::sort(out.begin(), out.end());
      return out;
   }

   // ---- undo ----

   Snapshot Capture()
   {
      const Studio& s = S();
      return Snapshot{ s.src, s.path, s.take, s.doc };
   }

   void PushUndo(Snapshot snap)
   {
      Studio& s = S();
      s.undo.push_back(std::move(snap));
      if (s.undo.size() > kUndoDepth)
         s.undo.erase(s.undo.begin());
      s.redo.clear();
   }
   void PushUndo() { PushUndo(Capture()); }

   void Restore(Snapshot& snap)
   {
      Studio& s = S();
      s.src = snap.src;
      s.path = snap.path;
      s.take = snap.take;
      s.doc = snap.doc;
      PruneSelection();
      s.dirty = true;
   }

   void Undo()
   {
      Studio& s = S();
      if (s.undo.empty())
         return;
      s.redo.push_back(Capture());
      Restore(s.undo.back());
      s.undo.pop_back();
   }

   void Redo()
   {
      Studio& s = S();
      if (s.redo.empty())
         return;
      s.undo.push_back(Capture());
      Restore(s.redo.back());
      s.redo.pop_back();
   }

   // ---- the view ----

   void ClampView()
   {
      Studio& s = S();
      const double total = std::max<double>(1.0, (double)Frames());
      s.viewLen = std::clamp(s.viewLen, std::min(32.0, total), total);
      s.viewStart = std::clamp(s.viewStart, 0.0, total - s.viewLen);
   }

   void ViewAll()
   {
      S().viewStart = 0.0;
      S().viewLen = (double)std::max<int64_t>(1, Frames());
   }

   void ZoomAround(double frame, double factor)
   {
      Studio& s = S();
      const double u = (frame - s.viewStart) / s.viewLen;
      s.viewLen *= factor;
      ClampView();
      s.viewStart = frame - u * s.viewLen;
      ClampView();
   }

   void ZoomToSelection()
   {
      Studio& s = S();
      const std::vector<int> idx = SelectedIndices();
      if (idx.empty())
      {
         ViewAll();
         return;
      }
      const double a = (double)s.doc.slices[(size_t)idx.front()].start, b = (double)s.doc.EndOf(idx.back());
      const double pad = (b - a) * tok::sample_studio_pad_ratio;
      s.viewStart = a - pad;
      s.viewLen = b - a + tok::sample_studio_view_len_ratio * pad;
      ClampView();
   }

   // ---- peaks ----

   void BuildMip(const SourceAudio& a, int block, Mip& m)
   {
      m.block = block;
      const int64_t n = a.Frames(), cols = (n + block - 1) / block;
      m.lo.assign((size_t)cols, 0.0f);
      m.hi.assign((size_t)cols, 0.0f);
      for (int64_t c = 0; c < cols; c++)
      {
         float lo = 0.0f, hi = 0.0f;
         for (int64_t i = c * block, e = std::min(n, (c + 1) * block); i < e; i++)
         {
            const float v = 0.5f * (a.l[(size_t)i] + a.r[(size_t)i]);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
         }
         m.lo[(size_t)c] = lo;
         m.hi[(size_t)c] = hi;
      }
   }

   void EnsurePeaks()
   {
      Studio& s = S();
      if (!s.src || (!s.mipFor.expired() && s.mipFor.lock() == s.src))
         return;
      s.mipFor = s.src;
      BuildMip(*s.src, 256, s.mip256);
      BuildMip(*s.src, 4096, s.mip4096);
   }

   // Min and max of the mono mix over [a, b), from the coarsest level that still resolves it.
   void RangeMinMax(int64_t a, int64_t b, float& lo, float& hi)
   {
      Studio& s = S();
      const SourceAudio& src = *s.src;
      a = std::clamp<int64_t>(a, 0, src.Frames());
      b = std::clamp<int64_t>(b, a, src.Frames());
      lo = hi = 0.0f;
      const Mip* m = b - a >= tok::sample_studio_m_ratio * 2 ? &s.mip4096 : b - a >= tok::sample_studio_range_min_max_limit * 2 ? &s.mip256 : nullptr;
      if (m != nullptr)
      {
         for (int64_t c = a / m->block, e = std::min<int64_t>((int64_t)m->lo.size(), (b + m->block - 1) / m->block); c < e; c++)
         {
            lo = std::min(lo, m->lo[(size_t)c]);
            hi = std::max(hi, m->hi[(size_t)c]);
         }
         return;
      }
      for (int64_t i = a; i < b; i++)
      {
         const float v = 0.5f * (src.l[(size_t)i] + src.r[(size_t)i]);
         lo = std::min(lo, v);
         hi = std::max(hi, v);
      }
   }

   // Min/max of the heard render (before the sample-wide pass) between two laid frames.
   void LaidMinMax(int64_t a, int64_t b, float& lo, float& hi)
   {
      const Studio& s = S();
      const std::vector<float>& v = s.heard->laidMono;
      a = std::clamp<int64_t>(a, 0, (int64_t)v.size());
      b = std::clamp<int64_t>(b, a, (int64_t)v.size());
      lo = hi = 0.0f;
      if (b - a >= tok::sample_studio_laid_min_max_ratio * 2 && !s.laid256.lo.empty())
      {
         for (int64_t c = a / 256, e = std::min<int64_t>((int64_t)s.laid256.lo.size(), (b + 255) / 256); c < e; c++)
         {
            lo = std::min(lo, s.laid256.lo[(size_t)c]);
            hi = std::max(hi, s.laid256.hi[(size_t)c]);
         }
         return;
      }
      for (int64_t i = a; i < b; i++)
      {
         lo = std::min(lo, v[(size_t)i]);
         hi = std::max(hi, v[(size_t)i]);
      }
   }

   // ---- the edit as heard ----

   void Rebuild()
   {
      Studio& s = S();
      StudioLoopPlayer& player = AudioEngine::Instance().StudioLoop();
      auto* buf = new Platform::SampleBuffer();
      buf->channels = 2;
      buf->sampleRate = Sr();
      double beats = 4.0;
      if (s.heard && !s.heard->l.empty())
      {
         const SliceRenderResult& h = *s.heard;
         // At another tempo the stretched copy plays, so a faster transport plays faster at the same pitch.
         const bool stretched = !s.playL.empty();
         const std::vector<float>& l = stretched ? s.playL : h.l;
         const std::vector<float>& r = stretched ? s.playR : h.r;
         buf->numFrames = (int)l.size();
         buf->channelData.resize(l.size() * 2);
         std::copy(l.begin(), l.end(), buf->channelData.begin());
         std::copy(r.begin(), r.end(), buf->channelData.begin() + (std::ptrdiff_t)l.size());
         // The edit lasts its own length scaled from the sample's tempo to the playback tempo; the player spans that
         // many of the transport's beats.
         const double secs = (double)h.l.size() / Sr() * (s.doc.sampleBpm > 0.0f ? (double)s.doc.sampleBpm / TargetBpm() : 1.0);
         beats = secs * Transport::Instance().Tempo() / 60.0;
      }
      player.Set(buf, beats, s.doc.wide.loop);
   }

   // Starts a render when the edit changed and none is running; a running one is cancelled and restarted after.
   void PumpRender()
   {
      Studio& s = S();
      if (s.job && s.job->done.load(std::memory_order_acquire))
      {
         if (s.job->ok && !s.job->cancel.load())
         {
            s.heard = std::make_shared<const SliceRenderResult>(std::move(s.job->res));
            s.heardDoc = std::move(s.job->doc);
            s.heardSrc = s.job->src;
            {
               SourceAudio m;
               m.l = s.heard->laidMono;
               m.r = s.heard->laidMono;
               BuildMip(m, 256, s.laid256);
            }
            s.playL = std::move(s.job->playL);
            s.playR = std::move(s.job->playR);
            Rebuild();
         }
         s.job.reset();
      }
      // A tempo change renders again, stretched to the new tempo; a transport change under the sample's own tempo
      // only re-spans the player.
      const double tempo = TargetBpm(), transport = Transport::Instance().Tempo();
      if (s.src && std::fabs(tempo - s.playTempo) > 1e-3)
      {
         s.playTempo = tempo;
         s.dirty = true;
      }
      if (std::fabs(transport - s.playTransport) > 1e-3)
      {
         s.playTransport = transport;
         if (!s.dirty)
            Rebuild();
      }
      if (!s.dirty)
         return;
      if (!s.src || s.doc.Empty())
      {
         s.dirty = false;
         s.heard.reset();
         s.playL.clear();
         s.playR.clear();
         Rebuild();
         return;
      }
      if (s.job)
      {
         s.job->cancel.store(true);
         return;
      }
      if (s.dragKind >= 0 && s.dragKind != 2 && s.dragKind != 3 && s.dragKind != 5)
         return; // a marker or slices in motion: render once they land
      // While a control is held, at most one render every 120 ms: each one crossfades in, so the sound follows the
      // drag without piling renders up.
      const double now = ImGui::GetTime();
      if (ImGui::IsAnyItemActive() && now - s.renderAt < 0.12)
         return;
      s.renderAt = now;
      s.dirty = false;
      // A slice's render covers its tail into the next slice: new audio under the same bounds (a move, a delete, a
      // paste, an undo) must not reuse it.
      if (s.cacheFor.lock() != s.src)
      {
         s.cache = std::make_shared<SliceRenderCache>();
         s.cacheFor = s.src;
      }
      s.cache->Retain(s.doc);
      auto job = std::make_shared<RenderJob>();
      if (s.doc.sampleBpm > 0.0f && std::fabs(s.playTempo - (double)s.doc.sampleBpm) > 0.01)
         job->tempo = s.playTempo;
      job->doc = s.doc;
      job->src = s.src;
      s.job = job;
      std::thread([job, src = s.src, doc = s.doc, cache = s.cache]()
                  {
                     job->ok = RenderSliceSet(*src, doc, cache.get(), &job->cancel, job->res);
                     if (job->ok && job->tempo > 0.0 && job->res.l.size() > 1)
                     {
                        job->playL = job->res.l;
                        job->playR = job->res.r;
                        const double k = (double)doc.sampleBpm / job->tempo;
                        StretchBuffer(job->playL, job->playR, src->sr, std::max<int64_t>(2, (int64_t)std::llround((double)job->res.l.size() * k)));
                     }
                     if (job->ok && doc.wide.loop && LoopSeamSteps(job->res.l, job->res.r))
                     {
                        if (job->playL.empty())
                        {
                           job->playL = job->res.l;
                           job->playR = job->res.r;
                        }
                        DeclickLoopSeam(job->playL, job->playR, src->sr);
                     }
                     job->done.store(true, std::memory_order_release);
                  })
         .detach();
   }

   // A new source: slices reset to one over the whole sample (the sample-wide settings stay).
   void SetSource(std::shared_ptr<const SourceAudio> src, const std::string& path, std::optional<TakeInfo> take, bool keepSlices)
   {
      Studio& s = S();
      const int64_t oldFrames = Frames();
      s.src = std::move(src);
      s.path = path;
      s.take = std::move(take);
      const int64_t n = Frames();
      if (keepSlices && oldFrames > 0 && !s.doc.Empty())
      {
         // The same take made again at another length: the markers keep their place in it.
         if (oldFrames != n)
         {
            const double k = (double)n / (double)oldFrames;
            for (Slice& sl : s.doc.slices)
               sl.start = std::min<int64_t>(n - 1, (int64_t)std::llround((double)sl.start * k));
            s.doc.endFrame = std::min<int64_t>(n, (int64_t)std::llround((double)s.doc.endFrame * k));
         }
      }
      else
      {
         s.doc.sampleBpm = (float)Transport::Instance().Tempo();
         s.doc.Reset(0, n);
         s.sel.clear();
         ViewAll();
      }
      ClampView();
      s.dirty = true;
      AudioEngine::Instance().StudioLoop().Restart();
   }

   // Audio in: record the chosen input into a new sample. Offered only while an input device exists.
   // Listed about once a second: the device query is not free and this runs every frame.
   const std::vector<Platform::AudioDeviceInfo>& AudioInputs()
   {
      static std::vector<Platform::AudioDeviceInfo> sInputs;
      static double sListedAt = -10.0;
      if (ImGui::GetTime() - sListedAt > tok::motion_s_rescan)
      {
         sListedAt = ImGui::GetTime();
         sInputs.clear();
         for (const Platform::AudioDeviceInfo& d : Platform::AudioListDevices())
            if (d.isInput && d.inputChannels > 0)
               sInputs.push_back(d);
      }
      return sInputs;
   }

   // Inside a DAW the input is the track the plugin sits on (the host main bus), never a device.
   bool HasAudioInput() { return Platform::PluginModeActive() || !AudioInputs().empty(); }

   void StopRecording(bool keep)
   {
      Studio& s = S();
      if (!s.recording)
         return;
      s.recording = false;
      if (Platform::PluginModeActive())
         PluginEngine::HostTapRemoveRef();
      else
         Platform::AudioInputCaptureRemoveRef();
      if (keep && s.recL.size() > tok::sample_studio_stop_recording_limit)
      {
         const double sr = AudioEngine::Instance().SampleRate() > 0.0 ? AudioEngine::Instance().SampleRate() : kRate;
         auto a = std::make_shared<SourceAudio>();
         a->sr = sr;
         a->l = std::move(s.recL);
         a->r = std::move(s.recR);
         const int n = (int)a->l.size();
         std::vector<float> inter((size_t)n * 2);
         for (int i = 0; i < n; i++)
         {
            inter[(size_t)i * 2] = a->l[(size_t)i];
            inter[(size_t)i * 2 + 1] = a->r[(size_t)i];
         }
         const std::string path = AudioRecordings::GenerateFilePath("studio-rec");
         const bool saved = AudioRecordings::WriteFloatWav(path, inter.data(), n, sr, 2);
         if (s.src)
            PushUndo();
         s.status = saved ? std::string(T("Recorded")) + " " + path : std::string(T("Recorded (not saved to disk)"));
         SetSource(std::move(a), saved ? path : std::string(), std::nullopt, false);
      }
      else
         s.status = s.recErr.empty() ? std::string(T("Nothing was recorded. Check the audio input and microphone permission"))
                                     : s.recErr;
      s.recL.clear();
      s.recR.clear();
   }

   void StartRecording()
   {
      Studio& s = S();
      if (s.recording || !HasAudioInput())
         return;
      s.recL.clear();
      s.recR.clear();
      s.recCursor = 0;
      s.recErr.clear();
      s.recording = true;
      if (Platform::PluginModeActive())
      {
         s.recCursor = PluginEngine::TapPosition();
         PluginEngine::HostTapAddRef();
      }
      else
         Platform::AudioInputCaptureAddRef();
      // The device rate is the recording's rate, so the engine has to be open before the first block.
      if (AudioEngine::Instance().SampleRate() <= 0.0)
      {
         gAudioStartError.clear();
         if (!StartAudioEngine(gAudioStartError))
            fprintf(stderr, "audio device: %s\n", gAudioStartError.c_str());
      }
      // Nothing else sounds while the input is taken, and no take in flight lands on it.
      if (Transport::Instance().IsPlaying())
         LaunchRequestTogglePlay();
      s.status = T("Recording from the audio input. Press R to stop");
   }

   // Per frame: pull what the device captured since last frame (the ring holds about a second).
   void PollRecording()
   {
      Studio& s = S();
      if (!s.recording)
         return;
      float bufL[4096], bufR[4096];
      if (Platform::PluginModeActive())
      {
         for (int guard = 0; guard < 64; guard++)
         {
            const int got = PluginEngine::ReadHostTap(bufL, bufR, 4096, s.recCursor);
            if (got <= 0)
               break;
            s.recL.insert(s.recL.end(), bufL, bufL + got);
            s.recR.insert(s.recR.end(), bufR, bufR + got);
         }
         if (s.recL.size() > (size_t)kRate * 600)
            StopRecording(true);
         return;
      }
      std::string err;
      Platform::AudioInputCapturePump(err);
      s.recErr = err;
      float* chans[2] = { bufL, bufR };
      for (int guard = 0; guard < 64; guard++)
      {
         // The call returns a channel count: only outFrames says how much audio came back.
         int got = 0;
         Platform::AudioInputCaptureRead(chans, 4096, 2, s.recCursor, 0, false, &got);
         if (got <= 0)
            break;
         s.recL.insert(s.recL.end(), bufL, bufL + got);
         s.recR.insert(s.recR.end(), bufR, bufR + got);
         if (got < 4096)
            break;
      }
      if (s.recL.size() > (size_t)kRate * 600)
         StopRecording(true); // ten minutes is plenty for one sample
   }

   bool LoadFile(const std::string& path)
   {
      Platform::SampleBuffer b;
      std::string err;
      if (!Platform::DecodeAudioFileToBuffer(path, b, err) || b.numFrames < 2 || b.channels < 1)
      {
         S().status = std::string(T("Could not open")) + " " + path + (err.empty() ? "" : ": " + err);
         return false;
      }
      auto a = std::make_shared<SourceAudio>();
      a->sr = b.sampleRate > 0.0 ? b.sampleRate : kRate;
      a->l.assign(b.channelData.begin(), b.channelData.begin() + b.numFrames);
      if (b.channels > 1)
         a->r.assign(b.channelData.begin() + b.numFrames, b.channelData.begin() + 2 * (std::ptrdiff_t)b.numFrames);
      else
         a->r = a->l;
      if (S().src)
         PushUndo();
      S().status.clear();
      S().dropTake = S().busy;
      SetSource(std::move(a), path, std::nullopt, false);
      return true;
   }

   bool IsAudioPath(const std::string& p)
   {
      static const std::vector<std::string> kExt = { "wav", "aif", "aiff", "mp3", "m4a", "aac", "caf", "flac", "ogg" };
      return HasExtension(p, kExt);
   }

   // ---- engine ----

   // A first take of the settings, or (pinned) the current take again with the dots as they are now.
   void Render(bool pinned)
   {
      Studio& s = S();
      GenerateSamplesNode& g = *s.gen;
      if (s.recording || (pinned && !s.take))
         return;
      g.part = (int)(pinned ? s.take->recipe.part : kParts[s.part]);
      g.bars = pinned ? s.take->recipe.bars : kBars[s.barsIdx];
      g.variation = pinned ? s.take->recipe.variation : s.variation;
      g.followScale = s.followScale;
      g.tone = g.energy = g.space = g.mood = 0.0f;
      if (pinned)
      {
         g.seed = (int)s.take->recipe.seed;
         g.card = s.take->card;
      }
      else
      {
         g.RollSeed();
         g.card = -1; // the style is drawn from the seed
      }
      s.busyCard = g.card >= 0 ? g.card % SampleStyles::Count() : g.seed % SampleStyles::Count();
      s.busy = true;
      s.busyPinned = pinned;
      g.Generate(pinned);
   }

   void PollEngine()
   {
      Studio& s = S();
      GenerateSamplesNode& g = *s.gen;
      g.Poll();
      if (!s.busy || g.GetState() == GenerateSamplesNode::State::Generating)
         return;
      s.busy = false;
      if (s.recording || s.dropTake)
      {
         s.dropTake = false;
         s.pendingDoc.reset(); // a take finished under a recording or a dropped file: it must not replace them
         return;
      }
      if (g.GetState() == GenerateSamplesNode::State::Failed || g.LoopL().empty())
      {
         s.pendingDoc.reset();
         return;
      }
      auto a = std::make_shared<SourceAudio>();
      a->sr = kRate;
      a->l = g.LoopL();
      a->r = g.LoopR();
      const bool keep = s.busyPinned && s.take.has_value();
      if (s.src && !s.pendingDoc)
         PushUndo();
      SetSource(std::move(a), std::string(), TakeInfo{ g.MadeRecipe(), s.busyCard }, keep);
      if (s.pendingDoc)
      {
         const int64_t n = Frames();
         SliceSet d = std::move(*s.pendingDoc);
         s.pendingDoc.reset();
         if (d.endFrame > 0 && d.endFrame != n)
         {
            const double k = (double)n / (double)d.endFrame;
            for (Slice& sl : d.slices)
               sl.start = std::min<int64_t>(n - 1, (int64_t)std::llround((double)sl.start * k));
            d.endFrame = n;
         }
         s.doc = std::move(d);
         ViewAll();
      }
   }

   // ---- slicing ----

   void Split(int64_t frame)
   {
      Studio& s = S();
      if (!s.src)
         return;
      frame = SnapToZeroCrossing(s.src->l.data(), s.src->r.data(), Frames(), frame, 64);
      Snapshot before = Capture();
      const int i = s.doc.SplitAt(frame);
      if (i < 0)
         return;
      PushUndo(std::move(before));
      s.doc.MarkHandEdited(true);
      SelectOnly(i);
      s.dirty = true;
   }

   void JoinSelected()
   {
      Studio& s = S();
      std::vector<int> idx = SelectedIndices();
      if (idx.size() == 1 && idx[0] == 0 && s.doc.Count() > 1)
         idx[0] = 1; // the first slice joins the one after it
      if (idx.empty())
         return;
      PushUndo();
      for (auto it = idx.rbegin(); it != idx.rend(); ++it)
         if (*it >= 1)
            s.doc.Join(*it);
      s.doc.MarkHandEdited(true);
      PruneSelection();
      if (s.sel.empty())
         SelectOnly(std::max(0, idx.front() - 1));
      s.dirty = true;
   }

   // Replacing hand-placed slices asks first; the auto-slicers only replace what is between the start and end.
   bool ConfirmReplace(std::function<void()> again)
   {
      Studio& s = S();
      if (s.replaceConfirmed || !s.doc.HandEdited() || s.doc.Count() <= 1)
      {
         s.replaceConfirmed = false;
         return true;
      }
      s.pendingReplace = std::move(again);
      s.openReplaceConfirm = true;
      return false;
   }

   void DrawReplaceConfirm()
   {
      Studio& s = S();
      if (s.openReplaceConfirm)
      {
         ImGui::OpenPopup(L("Replace the slices?##studioReplace"));
         s.openReplaceConfirm = false;
      }
      if (!DialogParts::Begin(L("Replace the slices?##studioReplace")))
         return;
      DialogParts::Title(T("Replace the slices?"));
      DialogParts::Message(T("Slices you placed by hand will be replaced."));
      const int pick = DialogParts::Buttons({ L("Cancel"), L("Replace") });
      if (pick == 1 && s.pendingReplace)
      {
         s.replaceConfirmed = true;
         std::function<void()> f = std::move(s.pendingReplace);
         f();
      }
      if (pick >= 0)
      {
         s.pendingReplace = nullptr;
         ImGui::CloseCurrentPopup();
      }
      DialogParts::End();
   }

   void SliceByGrid(double perStep)
   {
      Studio& s = S();
      if (!s.src || !ConfirmReplace([perStep] { SliceByGrid(perStep); }))
         return;
      PushUndo();
      s.doc.FromGrid(perStep, s.doc.StartFrame(), s.doc.endFrame);
      s.sel.clear();
      s.dirty = true;
   }

   void SliceEqual(int n)
   {
      Studio& s = S();
      if (!s.src || !ConfirmReplace([n] { SliceEqual(n); }))
         return;
      PushUndo();
      s.doc.FromEqual(n, s.doc.StartFrame(), s.doc.endFrame);
      s.sel.clear();
      s.dirty = true;
   }

   void SliceByTransients(float sensitivity)
   {
      Studio& s = S();
      if (!s.src || s.onsetJob || !ConfirmReplace([sensitivity] { SliceByTransients(sensitivity); }))
         return;
      auto job = std::make_shared<OnsetJob>();
      job->from = s.doc.StartFrame();
      job->to = s.doc.endFrame;
      s.onsetJob = job;
      std::thread([job, src = s.src, sensitivity]()
                  {
                     std::vector<float> mono((size_t)(job->to - job->from));
                     for (size_t i = 0; i < mono.size(); i++)
                        mono[i] = 0.5f * (src->l[(size_t)job->from + i] + src->r[(size_t)job->from + i]);
                     SlicerDsp::Params p;
                     p.sensitivity = sensitivity;
                     SlicerDsp::Detect(mono.data(), (int)mono.size(), src->sr, p, job->onsets, job->strengths, &job->abort);
                     job->done.store(true, std::memory_order_release);
                  })
         .detach();
   }

   void PollOnsets()
   {
      Studio& s = S();
      if (!s.onsetJob || !s.onsetJob->done.load(std::memory_order_acquire))
         return;
      std::shared_ptr<OnsetJob> job = std::move(s.onsetJob);
      if (!s.src || job->to > Frames())
         return;
      PushUndo();
      s.doc.FromOnsets(job->onsets, job->strengths, job->from, job->to, s.onsetMax);
      s.sel.clear();
      s.dirty = true;
   }

   void ClearSlices()
   {
      Studio& s = S();
      if (!s.src || s.doc.Count() <= 1)
         return;
      PushUndo();
      const int64_t a = s.doc.StartFrame(), b = s.doc.endFrame;
      s.doc.Reset(a, b);
      s.sel.clear();
      s.dirty = true;
   }

   // Sample gain so the edit peaks at -0.3 dBFS.
   void Normalise()
   {
      Studio& s = S();
      if (!s.heard)
         return;
      const float peak = PeakOf(s.heard->l, s.heard->r);
      if (peak < 1e-6f)
         return;
      PushUndo();
      s.doc.wide.gainDb += -0.3f - 20.0f * std::log10(peak);
      s.dirty = true;
   }

   // ---- out of the studio ----

   std::string FileSafe(std::string name)
   {
      for (char& ch : name)
         ch = std::isalnum((unsigned char)ch) ? ch : ch == '#' ? 's' : '-';
      name.erase(std::unique(name.begin(), name.end(), [](char a, char b) { return a == '-' && b == '-'; }), name.end());
      return name;
   }

   std::string SourceName()
   {
      const Studio& s = S();
      if (s.take)
         return FileSafe(std::string("generated ") + SampleStyles::At(s.take->card).name + " " + SampleStyles::PartName(s.take->recipe.part));
      if (!s.path.empty())
      {
         std::string base = s.path.substr(s.path.find_last_of("/\\") + 1);
         base = base.substr(0, base.find_last_of('.'));
         return FileSafe(base + " edit");
      }
      return "sample";
   }

   bool WriteAudio(const std::string& path, const std::vector<float>& l, const std::vector<float>& r, AudioFileWriter::Format fmt, int bits)
   {
      std::vector<float> inter(l.size() * tok::sample_studio_write_audio_ratio);
      for (size_t i = 0; i < l.size(); i++)
      {
         inter[i * 2] = l[i];
         inter[i * 2 + 1] = r[i];
      }
      AudioFileWriter w;
      if (!w.Open(path, Sr(), 2, fmt, bits))
         return false;
      w.Append(inter.data(), (int)l.size());
      w.Close();
      return true;
   }

   // A generated take leaving the studio (written, sliced, made a node or a patch) is a kept take (LearningLog).
   void NoteKept(const char* how)
   {
      Studio& s = S();
      if (s.take && s.gen && s.gen->HasLoopToExport())
         LearningLog::TakeKept(s.gen.get(), how, s.gen->LoopL().data(), s.gen->LoopR().data(), (int)s.gen->LoopL().size(),
                               GenerateSamplesNode::kLoopRate);
   }

   // The edit as heard, rendered now (not the cached result, which may be a step behind). "" on failure.
   std::string WriteEdit(std::string path, const char* ext, AudioFileWriter::Format fmt, int bits, SliceRenderResult* outRes = nullptr)
   {
      Studio& s = S();
      if (!s.src)
         return std::string();
      SliceRenderResult res;
      RenderSliceSet(*s.src, s.doc, s.cache.get(), nullptr, res);
      if (res.l.empty())
         return std::string();
      if (path.empty())
         path = AudioRecordings::GenerateFilePath(SourceName(), ext);
      if (!WriteAudio(path, res.l, res.r, fmt, bits))
         return std::string();
      NoteKept("export");
      if (outRes != nullptr)
         *outRes = std::move(res);
      return path;
   }

   void Export(const char* ext, AudioFileWriter::Format fmt, int bits)
   {
      const std::string path = WriteEdit(std::string(), ext, fmt, bits);
      if (!path.empty())
         Platform::RevealInFileManager(path);
   }

   // Each slice through its own chain, one file per slice. Returns the paths in slice order.
   std::vector<std::string> WriteSlices(const std::string& folder)
   {
      Studio& s = S();
      std::vector<std::string> out;
      if (!s.src)
         return out;
      const std::string base = SourceName();
      for (int i = 0; i < s.doc.Count(); i++)
      {
         std::vector<float> l, r;
         int64_t body = 0;
         RenderSlice(*s.src, s.doc, i, false, l, r, body);
         if (l.empty())
            continue;
         char num[16];
         snprintf(num, sizeof(num), "%s", UiFmt::Pad2(i + 1).c);
         const std::string name = base + "-" + num + (s.doc.slices[(size_t)i].name.empty() ? "" : "-" + FileSafe(s.doc.slices[(size_t)i].name));
         const std::string path = folder.empty() ? AudioRecordings::GenerateFilePath(name, "wav") : folder + "/" + name + ".wav";
         if (WriteAudio(path, l, r, AudioFileWriter::Format::Wav, 24))
            out.push_back(path);
      }
      return out;
   }

   void ExportSlices()
   {
      const std::string folder = Platform::OpenFolderDialog(T("Export slices to"));
      if (folder.empty())
         return;
      const std::vector<std::string> paths = WriteSlices(folder);
      if (!paths.empty())
      {
         NoteKept("slices");
         Platform::RevealInFileManager(paths.front());
      }
   }

   // The slice starts in the written file, 0..1, for the Slicer.
   std::vector<float> SliceFractions(const SliceRenderResult& res)
   {
      const Studio& s = S();
      std::vector<float> f;
      if (res.laidFrames <= 0 || res.outStart.size() < tok::sample_studio_slice_fractions_limit)
         return f;
      const double laid = (double)res.laidFrames;
      for (size_t i = 0; i + 1 < res.outStart.size(); i++)
         f.push_back((float)((double)res.outStart[i] / laid));
      if (s.doc.wide.reverse)
      {
         for (float& x : f)
            x = 1.0f - x;
         f.erase(f.begin()); // what was the first start is now the end
         f.insert(f.begin(), 0.0f);
         for (size_t i = 1; i < f.size(); i++)
            f[i] = 1.0f - (float)((double)res.outStart[res.outStart.size() - 1 - i] / laid);
         std::sort(f.begin(), f.end());
      }
      if (res.bounced)
         for (float& x : f)
            x *= tok::sample_studio_x;
      return f;
   }

   // The chain that made the take (only what feeds its tap), with an Audio Out on it, pasted onto the canvas inside
   // a Group.
   void ConvertToPatch()
   {
      const Studio& s = S();
      if (!s.take)
         return;
      const SampleStyles::Compiled c = SampleStyles::Compile(s.take->recipe);
      if (!c.error.empty())
         return;
      int tap = 0;
      const std::string chain = SampleStyles::UpstreamOf(c.patch, c.tap, tap);
      int out = 0; // nodes are renumbered 1..n
      for (size_t at = 0; (at = chain.find("node ", at)) != std::string::npos; at += 5)
         if (at == 0 || chain[at - 1] == '\n')
            out++;
      // The clipboard header, then the patch body's own header line: without it the reader rejects the paste.
      const std::string ver = std::to_string(Patch::FormatVersion());
      const std::string text = "infinite-nodes v" + ver + "\ninfinite-patch " + ver + "\n" + chain + "node " +
                               std::to_string(out + 1) + " Utility Audio Out\nend\naud " + std::to_string(out + 1) +
                               " 0 " + std::to_string(tap) + "\n";
      const ImVec2 at = FindFreeSpawnPosition(gViewCenterCanvas);
      const NodePasteResult res = NodeClipboardPaste(text, at);
      if (!res.ok || res.newIndices.empty())
         return;
      // A tiny box at the paste point: the group's auto-fit sizes it around its members from the next frame.
      gSuppressUndoCheckpoints = true;
      if (GraphNode* ggn = SpawnNode("Group", "Compositing", at.x, at.y))
         if (auto* grp = dynamic_cast<GroupNode*>(ggn->node.get()))
         {
            grp->label = std::string(SampleStyles::At(s.take->card).name) + " " + SampleStyles::PartName(s.take->recipe.part);
            grp->width = tok::sample_studio_width;
            grp->height = tok::sample_studio_height;
            gGroupMembers[grp] = std::set<int>(res.newIndices.begin(), res.newIndices.end());
         }
      gSuppressUndoCheckpoints = false;
      gPatchDirty = true;
      NoteKept("patch");
   }

   // A node that plays the edit: Generate Samples keeps the recipe (it re-renders the same take between the start
   // and end markers), the others load the edit as heard from a .wav in the Recordings folder. The Slicer gets
   // these slices.
   GraphNode* ConvertToNode(const char* type)
   {
      Studio& s = S();
      if (!s.src)
         return nullptr;
      const bool generator = std::strcmp(type, "Generate Samples") == 0;
      if (generator && !s.take)
         return nullptr;
      SliceRenderResult res;
      const std::string wav = generator ? std::string() : WriteEdit(std::string(), "wav", AudioFileWriter::Format::Wav, 24, &res);
      if (!generator && wav.empty())
         return nullptr;
      PushUndoCheckpoint("Add sample from studio");
      GraphNode* gn = CanvasLink::Add(type, "Synths");
      if (gn == nullptr)
         return nullptr;
      INode* node = gn->node.get();
      if (generator)
      {
         if (auto* n = dynamic_cast<GenerateSamplesNode*>(node))
         {
            const TakeInfo& t = *s.take;
            n->part = (int)t.recipe.part;
            n->bars = t.recipe.bars;
            n->seed = (int)t.recipe.seed;
            n->card = t.card;
            n->variation = t.recipe.variation;
            n->tone = t.recipe.tone;
            n->energy = t.recipe.energy;
            n->space = t.recipe.space;
            n->mood = t.recipe.mood;
            n->followTransport = true;
            n->followScale = s.followScale;
            n->keepSeed = true;
            n->Generate();
            NoteKept("node");
            const double total = (double)std::max<int64_t>(1, Frames());
            n->start = (float)((double)s.doc.StartFrame() / total);
            n->end = (float)((double)s.doc.endFrame / total);
         }
      }
      else if (auto* n = dynamic_cast<SamplerNode*>(node))
         n->LoadFile(wav);
      else if (auto* n = dynamic_cast<SlicerNode*>(node))
      {
         n->LoadFile(wav);
         if (s.doc.Count() > 1)
            n->SetSlices(SliceFractions(res));
      }
      else if (auto* n = dynamic_cast<MolderNode*>(node))
         n->LoadFile(wav);
      else if (auto* n = dynamic_cast<GrainMolderNode*>(node))
         n->LoadFile(wav);
      else if (auto* n = dynamic_cast<PaulStretchNode*>(node))
         n->LoadFile(wav);
      else if (auto* n = dynamic_cast<GranularNode*>(node))
         n->LoadFile(wav);
      gPatchDirty = true;
      return gn;
   }

   // The selected slices, each as heard, to a Sampler of its own on the canvas.
   void SelectedToSamplers()
   {
      Studio& s = S();
      const std::vector<int> idx = SelectedIndices();
      if (!s.src || idx.empty())
         return;
      PushUndoCheckpoint(idx.size() > 1 ? "Slices to Samplers" : "Slice to Sampler");
      gSuppressUndoCheckpoints = true;
      ImVec2 pos = FindFreeSpawnPosition(gViewCenterCanvas);
      for (int i : idx)
      {
         std::vector<float> l, r;
         int64_t body = 0;
         RenderSlice(*s.src, s.doc, i, false, l, r, body);
         if (l.empty())
            continue;
         const std::string path = AudioRecordings::GenerateFilePath(SourceName() + "-" + FileSafe(SliceLabel(s.doc, i)), "wav");
         if (!WriteAudio(path, l, r, AudioFileWriter::Format::Wav, 24))
            continue;
         pos = FindFreeSpawnPosition(pos);
         if (GraphNode* gn = SpawnNode("Sampler", "Synths", pos.x, pos.y))
            if (auto* n = dynamic_cast<SamplerNode*>(gn->node.get()))
               n->LoadFile(path);
      }
      gSuppressUndoCheckpoints = false;
      gPatchDirty = true;
      NoteKept("samplers");
   }

   // Play: the edit on the transport, with audio handed to the studio the way Timeline audio takes it from the canvas.
   // Nothing of the Studio is heard: the loop's gain is 0 and a slice preview in flight is cut.
   void SilenceStudio()
   {
      AudioEngine::Instance().StudioLoop().SetGain(0.0f);
      AudioEngine::Instance().Preview().Stop();
   }

   void SetStudioAudio(bool on)
   {
      if (on == (gAudioMode == AudioMode::Studio))
         return;
      if (!on)
         SilenceStudio();
      gAudioMode = on ? AudioMode::Studio : AudioMode::Canvas;
      if (on && AudioEngine::Instance().SampleRate() <= 0.0)
      {
         gAudioStartError.clear();
         if (!StartAudioEngine(gAudioStartError))
            fprintf(stderr, "audio device: %s\n", gAudioStartError.c_str());
      }
      RebuildAudioTopology();
   }

   // Play the edit from a source frame (its place in the render as heard).
   void PlayFrom(double frame)
   {
      if (S().recording)
         return;
      Studio& s = S();
      if (!s.heard || s.heard->laidFrames <= 0 || s.heardDoc.Empty())
         return;
      double u = SourceToLaid(s.heardDoc, *s.heard, (int64_t)frame) / (double)s.heard->laidFrames;
      if (s.doc.wide.reverse)
         u = 1.0 - u;
      if (s.heard->bounced)
         u *= 0.5;
      SetStudioAudio(true);
      AudioEngine::Instance().StudioLoop().PlayFrom(std::clamp(u, 0.0, 0.999));
      if (!Transport::Instance().IsPlaying())
         LaunchRequestTogglePlay();
   }

   // Moves the playhead. Silent: a stopped edit stays stopped; a playing one carries on from the new place.
   void PlaceHead(double frame)
   {
      Studio& s = S();
      s.headFrame = frame;
      if (Transport::Instance().IsPlaying() && gAudioMode == AudioMode::Studio)
         PlayFrom(frame);
   }

   void TogglePlay()
   {
      if (S().recording)
         return; // the input has the room
      const bool playing = Transport::Instance().IsPlaying();
      if (!playing && S().headFrame >= 0.0)
      {
         PlayFrom(S().headFrame);
         return;
      }
      if (!playing)
      {
         SetStudioAudio(true);
         AudioEngine::Instance().StudioLoop().Restart();
      }
      LaunchRequestTogglePlay();
   }

   // One slice through its chain, on the preview voice (no transport needed).
   void Audition(int i)
   {
      if (S().recording)
         return;
      Studio& s = S();
      if (!s.src || i < 0 || i >= s.doc.Count())
         return;
      // The preview voice sits outside the canvas topology, so it sounds whatever the mode: only with the Studio's
      // own audio on is it allowed to.
      if (gAudioMode != AudioMode::Studio || AudioEngine::Instance().SampleRate() <= 0.0)
      {
         s.status = T("Turn on Sample Audio to hear a slice");
         return;
      }
      std::vector<float> l, r;
      int64_t body = 0;
      RenderSlice(*s.src, s.doc, i, false, l, r, body);
      if (l.empty())
         return;
      auto* buf = new Platform::SampleBuffer();
      buf->channels = 2;
      buf->sampleRate = Sr();
      buf->numFrames = (int)l.size();
      buf->channelData.resize(l.size() * 2);
      std::copy(l.begin(), l.end(), buf->channelData.begin());
      std::copy(r.begin(), r.end(), buf->channelData.begin() + (std::ptrdiff_t)l.size());
      AudioEngine::Instance().Preview().Play(buf);
      s.auditions++;
   }

   // ---- slice edits from keys and menus ----

   template <typename F>
   void EditSelected(F f)
   {
      Studio& s = S();
      const std::vector<int> idx = SelectedIndices();
      if (idx.empty())
         return;
      PushUndo();
      for (int i : idx)
         f(s.doc.slices[(size_t)i].p);
      s.dirty = true;
   }

   // A Shift+arrow step of a slice's Length, landing exactly on 1x on the way through.
   static float Mould(float r) { return std::fabs(r - 1.0f) < tok::sample_studio_mould_limit ? 1.0f : std::clamp(r, tok::sample_studio_edit_selected_lo, tok::sample_studio_edit_selected_hi); }

   void SelectStep(int dir)
   {
      Studio& s = S();
      if (s.doc.Empty())
         return;
      const int cur = s.sel.empty() ? (dir > 0 ? -1 : s.doc.Count()) : s.doc.IndexOfId(s.primary);
      const int next = std::clamp(cur + dir, 0, s.doc.Count() - 1);
      SelectOnly(next);
      const double a = (double)s.doc.slices[(size_t)next].start, b = (double)s.doc.EndOf(next);
      if (a < s.viewStart || b > s.viewStart + s.viewLen)
      {
         s.viewStart = (a + b) * 0.5 - s.viewLen * 0.5;
         ClampView();
      }
   }

   // ---- the waveform ----

   // The wave is drawn in time as heard: a slice stretched to 2x is twice as wide, so the playhead crosses every
   // slice at the same speed. `W` maps a source frame to that time (in frames, equal to the source where nothing is
   // stretched); each slice's stretch comes from the last render, by slice id, so it lags an edit by one render.
   struct WaveGeom
   {
      ImVec2 mn, mx; // the main wave area
      std::vector<double> src, warped; // slice boundaries (then the end marker), in source frames and as heard
      double w0 = 0.0, w1 = 1.0;       // the view, as heard

      void Build()
      {
         const Studio& s = S();
         src.clear();
         warped.clear();
         std::map<uint16_t, double> ratio;
         if (s.heard && s.heard->outStart.size() >= (size_t)s.heardDoc.Count() + 1)
            for (int i = 0; i < s.heardDoc.Count(); i++)
               if (const double len = (double)(s.heardDoc.EndOf(i) - s.heardDoc.slices[(size_t)i].start); len > 0.0)
                  ratio[s.heardDoc.slices[(size_t)i].id] = (double)(s.heard->outStart[(size_t)i + 1] - s.heard->outStart[(size_t)i]) / len;
         double at = (double)s.doc.StartFrame();
         for (int i = 0; i < s.doc.Count(); i++)
         {
            src.push_back((double)s.doc.slices[(size_t)i].start);
            warped.push_back(at);
            const auto it = ratio.find(s.doc.slices[(size_t)i].id);
            double rt = it != ratio.end() ? std::clamp(it->second, 0.01, 100.0) : 1.0;
            const SliceParams& sp = s.doc.slices[(size_t)i].p;
            if (sp.stretchMode >= 1 && !sp.fitToGrid) // the stretch modes ripple: the border follows the edit at once, not a render later
               rt = std::clamp((double)sp.lengthRatio, 0.25, 4.0);
            at += (double)(s.doc.EndOf(i) - s.doc.slices[(size_t)i].start) * rt;
         }
         src.push_back((double)s.doc.endFrame);
         warped.push_back(at);
         w0 = W(s.viewStart);
         w1 = std::max(w0 + 1.0, W(s.viewStart + s.viewLen));
      }
      // Source frame -> as heard, and back (identity before the first slice and past the end marker).
      double W(double f) const
      {
         if (src.size() < tok::sample_studio_w_limit || f <= src.front())
            return f;
         if (f >= src.back())
            return warped.back() + (f - src.back());
         const size_t k = (size_t)(std::upper_bound(src.begin(), src.end(), f) - src.begin()) - 1;
         const double len = src[k + 1] - src[k];
         return warped[k] + (len > 0.0 ? (f - src[k]) / len * (warped[k + 1] - warped[k]) : 0.0);
      }
      double Unwarp(double v) const
      {
         if (src.size() < tok::sample_studio_unwarp_limit || v <= warped.front())
            return v;
         if (v >= warped.back())
            return src.back() + (v - warped.back());
         const size_t k = (size_t)(std::upper_bound(warped.begin(), warped.end(), v) - warped.begin()) - 1;
         const double len = warped[k + 1] - warped[k];
         return src[k] + (len > 0.0 ? (v - warped[k]) / len * (src[k + 1] - src[k]) : 0.0);
      }
      float XOfW(double v) const { return mn.x + (float)((v - w0) / (w1 - w0)) * (mx.x - mn.x); }
      double WAt(float x) const { return w0 + (double)(x - mn.x) / (double)(mx.x - mn.x) * (w1 - w0); }
      double FrameAt(float x) const { return Unwarp(WAt(x)); }
      float XOf(double f) const { return XOfW(W(f)); }
   };

   int64_t GridFrame(double f, bool flip);

   // The ruler the Timeline and the Piano Roll have: click or drag places the playhead; it lands on
   // release, and a playing edit carries on from there.
   void DrawRuler(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const WaveGeom& g)
   {
      Studio& s = S();
      ImGui::SetCursorScreenPos(mn);
      UiInteract::Hit("##studioRuler", ImVec2(mx.x - mn.x, mx.y - mn.y));
      const double fpb = FramesPerBeat();
      const TimeRuler::Axis axis { mn.x, mx.x, g.w0 / fpb, (mx.x - mn.x) / std::max(1e-9, (g.w1 - g.w0) / fpb), 4.0 };
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Click or drag to place the playhead"));
      if (ImGui::IsItemActive() && Frames() > 0)
         s.scrubFrame = std::clamp((double)GridFrame(axis.Beat(ImGui::GetIO().MousePos.x) * fpb, false), 0.0, (double)Frames());
      else if (s.scrubFrame >= 0.0)
      {
         PlaceHead(s.scrubFrame);
         s.scrubFrame = -1.0;
      }
      TimeRuler::Background(dl, axis, mn.y);
      if (s.ruler == 0)
         TimeRuler::DrawBars(dl, axis, mn.y);
      else if (s.ruler == 1)
         TimeRuler::DrawUnits(dl, axis, mn.y, fpb / Sr(), 0.0001, [](double sec, double step) { return ArrangeFormatSeconds(sec, step < 1.0); });
      else
         TimeRuler::DrawUnits(dl, axis, mn.y, fpb, 1.0, [](double f, double) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%s", UiFmt::F0(f).c);
            return std::string(buf);
         });
   }

   // ui-content-begin: sample studio: the waveform and its overview are the sample
   void DrawOverview(ImDrawList* dl, ImVec2 mn, ImVec2 mx)
   {
      Studio& s = S();
      const float w = mx.x - mn.x;
      ImGui::SetCursorScreenPos(mn);
      UiInteract::Hit("##studioOverview", ImVec2(w, mx.y - mn.y));
      dl->AddRectFilled(mn, mx, ImGui::GetColorU32(ImGuiCol_FrameBg, tok::sample_studio_overview_color_alpha_mul), tok::sample_studio_overview_radius);
      const double total = (double)Frames();
      if (total <= 0.0)
         return;
      if (ImGui::IsItemActive())
      {
         s.viewStart = (double)(ImGui::GetIO().MousePos.x - mn.x) / w * total - s.viewLen * 0.5;
         ClampView();
      }
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Drag to move the view; double-click to see it all"));
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
         ViewAll();
      const float mid = (mn.y + mx.y) * 0.5f, amp = (mx.y - mn.y) * tok::sample_studio_amp_ratio;
      const ImU32 col = ImGui::GetColorU32(ImGuiCol_TextDisabled, tok::sample_studio_overview_color_alpha_mul);
      for (int x = 0; x < (int)w; x++)
      {
         float lo, hi;
         RangeMinMax((int64_t)(total * x / w), (int64_t)(total * (x + 1) / w), lo, hi);
         dl->AddLine(ImVec2(mn.x + x + tok::px_align, mid - hi * amp), ImVec2(mn.x + x + tok::px_align, mid - lo * amp + tok::space_0_25), col);
      }
      const float va = mn.x + (float)(s.viewStart / total) * w, vb = mn.x + (float)((s.viewStart + s.viewLen) / total) * w;
      dl->AddRectFilled(ImVec2(va, mn.y), ImVec2(std::max(va + tok::space_0_5, vb), mx.y), AccentU32(tok::sample_studio_accent_alpha_sm), tok::radius_cell);
      dl->AddRect(ImVec2(va, mn.y), ImVec2(std::max(va + tok::space_0_5, vb), mx.y), AccentU32(tok::sample_studio_accent_alpha_lg), tok::radius_cell);
   }
   // ui-content-end

   // The marker under x: kind 0 a slice start (its index), kind 1 the end marker. -1 when none is within reach.
   int MarkerAt(const WaveGeom& g, float x, int& index)
   {
      Studio& s = S();
      float best = 6.0f;
      int kind = -1;
      for (int i = 0; i < s.doc.Count(); i++)
         if (const float d = std::fabs(g.XOf((double)s.doc.slices[(size_t)i].start) - x); d < best)
         {
            best = d;
            kind = 0;
            index = i;
         }
      if (const float d = std::fabs(g.XOf((double)s.doc.endFrame) - x); d < best)
      {
         kind = 1;
         index = -1;
      }
      return kind;
   }

   // A frame on the 16th grid when snapping is on (the split and the scissors use it; Split then finds a zero crossing).
   int64_t GridFrame(double f, bool flip = false)
   {
      const Studio& s = S();
      if ((s.snapGrid != flip) && s.doc.sampleBpm > 0.0f)
      {
         const double step = FramesPerBeat() / 4.0;
         f = std::round(f / step) * step;
      }
      return (int64_t)std::llround(f);
   }

   // A slice's fade in or out, in source frames (the drawing works on the source, before stretch).
   int64_t FadeFrames(const SliceSet& d, int i, bool in)
   {
      const SliceParams& p = d.slices[(size_t)i].p;
      const int64_t len = d.EndOf(i) - d.slices[(size_t)i].start;
      return std::clamp<int64_t>((int64_t)((in ? p.fadeInMs : p.fadeOutMs) * 0.001 * Sr()), 0, len);
   }
   int64_t FadeFrames(int i, bool in) { return FadeFrames(S().doc, i, in); }

   // The slice's level at a source frame as drawn: its gain and its fades (the render's curve, SliceRender.cpp Fade).
   float LevelAt(const SliceSet& d, int i, int64_t f)
   {
      const SliceParams& p = d.slices[(size_t)i].p;
      float g = p.gainDb <= -60.0f ? 0.0f : std::pow(10.0f, p.gainDb / 20.0f);
      const float e = std::pow(2.0f, 2.0f * std::clamp(p.fadeCurve, -1.0f, 1.0f));
      const int64_t a = d.slices[(size_t)i].start, b = d.EndOf(i);
      if (const int64_t fi = FadeFrames(d, i, true); fi > 0 && f - a < fi)
         g *= std::pow(std::clamp((float)(f - a) / (float)fi, 0.0f, 1.0f), e);
      if (const int64_t fo = FadeFrames(d, i, false); fo > 0 && b - f < fo)
         g *= std::pow(std::clamp((float)(b - f) / (float)fo, 0.0f, 1.0f), e);
      return g;
   }
   float LevelAt(int i, int64_t f) { return LevelAt(S().doc, i, f); }

   // The fade handle under the pointer: 2 a fade in, 3 a fade out (its slice in `index`), -1 none.
   int FadeHandleAt(const WaveGeom& g, ImVec2 m, int& index)
   {
      Studio& s = S();
      const float hy = g.mn.y + kTabH + kFadeHandleY;
      if (std::fabs(m.y - hy) > 7.0f)
         return -1;
      for (int i = 0; i < s.doc.Count(); i++)
      {
         const int64_t a = s.doc.slices[(size_t)i].start, b = s.doc.EndOf(i);
         if (g.XOf((double)b) - g.XOf((double)a) < tok::sample_studio_fade_at_limit)
            continue;
         if (std::fabs(g.XOf((double)(a + FadeFrames(i, true))) - m.x) < tok::sample_studio_fade_handle_at_limit)
         {
            index = i;
            return 2;
         }
         if (std::fabs(g.XOf((double)(b - FadeFrames(i, false))) - m.x) < tok::sample_studio_fade_handle_at_limit)
         {
            index = i;
            return 3;
         }
      }
      return -1;
   }

   // The fade curve under the pointer (within 8 px of the line): 2 a fade in, 3 a fade out, -1 none.
   int FadeCurveAt(const WaveGeom& g, ImVec2 m, int& index)
   {
      Studio& s = S();
      const float hy = g.mn.y + kTabH + kFadeHandleY, bottom = g.mx.y - 1.0f;
      const int i = s.doc.IndexAt((int64_t)g.FrameAt(m.x));
      if (i < 0)
         return -1;
      const int64_t a = s.doc.slices[(size_t)i].start, b = s.doc.EndOf(i), fi = FadeFrames(i, true), fo = FadeFrames(i, false);
      const float e = std::pow(2.0f, 2.0f * std::clamp(s.doc.slices[(size_t)i].p.fadeCurve, -1.0f, 1.0f));
      for (int h = 2; h <= 3; h++)
      {
         const float x0 = h == 2 ? g.XOf((double)a) : g.XOf((double)(b - fo)), x1 = h == 2 ? g.XOf((double)(a + fi)) : g.XOf((double)b);
         if ((h == 2 ? fi : fo) <= 0 || m.x < x0 || m.x > x1 || x1 - x0 < tok::sample_studio_fade_curve_at_limit)
            continue;
         const float u = (m.x - x0) / (x1 - x0), env = std::pow(h == 2 ? u : 1.0f - u, e);
         if (std::fabs(m.y - (bottom - (bottom - hy) * env)) < 8.0f)
         {
            index = i;
            return h;
         }
      }
      return -1;
   }

   // Slices first..last move, audio and settings, to sit before slice `to` (Count(): the end). The source is laid
   // again in the new order between the start and end markers.
   void MoveSlices(int first, int last, int to)
   {
      Studio& s = S();
      SliceSet& d = s.doc;
      if (!s.src || first < 0 || last >= d.Count() || first > last || (to >= first && to <= last + 1))
         return;
      PushUndo();
      std::vector<Slice> order(d.slices.begin(), d.slices.end());
      std::vector<std::pair<int64_t, int64_t>> spans;
      for (int i = 0; i < d.Count(); i++)
         spans.push_back({ d.slices[(size_t)i].start, d.EndOf(i) });
      std::vector<int> idx;
      for (int i = 0; i < d.Count(); i++)
         if (i < first || i > last)
            idx.push_back(i);
      const int at = to > last ? to - (last - first + 1) : to;
      for (int k = first; k <= last; k++)
         idx.insert(idx.begin() + at + (k - first), k);
      const SourceAudio& o = *s.src;
      auto a = std::make_shared<SourceAudio>();
      a->sr = o.sr;
      const int64_t lo = d.StartFrame();
      a->l.assign(o.l.begin(), o.l.begin() + lo);
      a->r.assign(o.r.begin(), o.r.begin() + lo);
      int64_t pos = lo;
      for (size_t k = 0; k < idx.size(); k++)
      {
         const auto [from, end] = spans[(size_t)idx[k]];
         a->l.insert(a->l.end(), o.l.begin() + from, o.l.begin() + end);
         a->r.insert(a->r.end(), o.r.begin() + from, o.r.begin() + end);
         d.slices[k] = order[(size_t)idx[k]];
         d.slices[k].start = pos;
         pos += end - from;
      }
      a->l.insert(a->l.end(), o.l.begin() + d.endFrame, o.l.end());
      a->r.insert(a->r.end(), o.r.begin() + d.endFrame, o.r.end());
      s.src = std::move(a);
      d.MarkHandEdited(true);
      s.dirty = true;
   }

   // ---- cutting the audio: delete, copy, paste ----

   void DeleteSelected()
   {
      Studio& s = S();
      const std::vector<int> idx = SelectedIndices();
      if (!s.src || idx.empty())
         return;
      // Deleting leaves the slice as silence, so the slices after it keep their place on the grid.
      PushUndo();
      auto a = std::make_shared<SourceAudio>(*s.src);
      for (int i : idx)
      {
         Slice& sl = s.doc.slices[(size_t)i];
         std::fill(a->l.begin() + sl.start, a->l.begin() + s.doc.EndOf(i), 0.0f);
         std::fill(a->r.begin() + sl.start, a->r.begin() + s.doc.EndOf(i), 0.0f);
         sl.p = SliceParams(); // a stretch or a gain on silence would only move the slices after it
      }
      s.src = std::move(a);
      s.doc.MarkHandEdited(true);
      s.dirty = true;
   }

   // The playhead as a source frame: where the edit is playing, else where it was placed; -1 when it is at the start.
   double HeadSourceFrame()
   {
      const Studio& s = S();
      const float u = AudioEngine::Instance().StudioLoop().Phase();
      if (u >= 0.0f && s.heard && s.heard->laidFrames > 0 && Transport::Instance().IsPlaying() && gAudioMode == AudioMode::Studio)
      {
         double k = u;
         if (s.heard->bounced)
            k = k < 0.5 ? k * 2.0 : 2.0 - k * 2.0;
         if (s.doc.wide.reverse)
            k = 1.0 - k;
         WaveGeom g;
         g.Build();
         return g.Unwarp((double)s.doc.StartFrame() + k * (double)s.heard->laidFrames);
      }
      return s.headFrame;
   }

   // The selection from its first slice to its last, audio and settings.
   std::optional<Clip> ClipOfSelection()
   {
      Studio& s = S();
      const std::vector<int> idx = SelectedIndices();
      if (!s.src || idx.empty())
         return std::nullopt;
      const int64_t lo = s.doc.slices[(size_t)idx.front()].start, hi = s.doc.EndOf(idx.back());
      Clip c;
      c.l.assign(s.src->l.begin() + lo, s.src->l.begin() + hi);
      c.r.assign(s.src->r.begin() + lo, s.src->r.begin() + hi);
      for (int k = idx.front(); k <= idx.back(); k++)
      {
         Slice sl = s.doc.slices[(size_t)k];
         sl.start -= lo;
         c.slices.push_back(sl);
      }
      return c;
   }

   void CopySelected()
   {
      if (auto c = ClipOfSelection())
         S().clip = std::move(c);
   }

   // Puts a clip's audio and slices in at source frame `at`. A frame inside a slice cuts it there first (the tail
   // keeps its settings); a frame within a hair of a cut lands on the cut. The copies become the selection.
   void InsertClip(const Clip& c, int64_t at)
   {
      Studio& s = S();
      const int64_t len = (int64_t)c.l.size();
      at = std::clamp(at, s.doc.StartFrame(), s.doc.endFrame);
      const int k = s.doc.IndexAt(at);
      const int64_t k0 = s.doc.slices[(size_t)k].start, k1 = s.doc.EndOf(k);
      bool cut = at > k0 && at < k1;
      if (cut && (at - k0 < 64 || k1 - at < 64 || s.doc.Count() + 1 + (int)c.slices.size() > SliceSet::kMaxSlices))
      {
         at = at - k0 <= k1 - at ? k0 : k1; // too close to a cut (or no room to split): the nearer cut
         cut = false;
      }
      if (s.doc.Count() + (int)c.slices.size() + (cut ? 1 : 0) > SliceSet::kMaxSlices)
      {
         s.status = T("A sample holds at most 64 slices");
         return;
      }
      PushUndo();
      auto a = std::make_shared<SourceAudio>(*s.src);
      a->l.insert(a->l.begin() + at, c.l.begin(), c.l.end());
      a->r.insert(a->r.begin() + at, c.r.begin(), c.r.end());
      if (cut)
      {
         // Split before the audio moves: the tail is a slice of its own that sounds as the slice did.
         const int i = s.doc.SplitAt(at, 1);
         if (i > 0)
         {
            s.doc.slices[(size_t)i].p = s.doc.slices[(size_t)i - 1].p;
            s.doc.slices[(size_t)i].p.fadeInMs = 0.0f;
            s.doc.slices[(size_t)i - 1].p.fadeOutMs = 0.0f;
         }
      }
      int pos = 0;
      while (pos < s.doc.Count() && s.doc.slices[(size_t)pos].start < at)
         pos++;
      for (Slice& sl : s.doc.slices)
         if (sl.start >= at)
            sl.start += len;
      s.doc.endFrame += len;
      s.sel.clear();
      for (size_t k2 = 0; k2 < c.slices.size(); k2++)
      {
         Slice sl = c.slices[k2];
         sl.id = s.doc.nextId++;
         sl.start += at;
         s.doc.slices.insert(s.doc.slices.begin() + pos + (std::ptrdiff_t)k2, sl);
         s.sel.push_back(sl.id);
      }
      s.primary = s.sel.front();
      s.src = std::move(a);
      s.doc.MarkHandEdited(true);
      ClampView();
      s.dirty = true;
   }

   // The copied slices go in at the playhead (the start of the sample while it sits at the start).
   void Paste()
   {
      Studio& s = S();
      if (!s.src || !s.clip || s.clip->l.empty() || s.doc.Empty())
         return;
      const double head = HeadSourceFrame();
      InsertClip(*s.clip, head >= 0.0 ? (int64_t)std::llround(head) : s.doc.StartFrame());
   }

   // Shift+D: the selection again, right after itself. The copies become the selection, so the next press chains.
   void DuplicateSelected()
   {
      Studio& s = S();
      const std::vector<int> idx = SelectedIndices();
      if (auto c = ClipOfSelection())
         InsertClip(*c, s.doc.EndOf(idx.back()));
   }

   void HandleWaveInput(const WaveGeom& g)
   {
      Studio& s = S();
      ImGuiIO& io = ImGui::GetIO();
      const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
      const bool cmd = io.KeyCtrl || io.KeySuper;
      const double mf = std::clamp(g.FrameAt(io.MousePos.x), 0.0, (double)Frames());

      // Two-finger pinch zooms around the pointer, as in the Timeline (read every frame so no backlog builds up).
      const double pinch = TrackpadPinchThisFrame();
      if (hovered && std::fabs(pinch) > 0.0005)
         ZoomAround(mf, 1.0 / std::max(0.2, 1.0 + pinch));

      // Wheel: scroll; Cmd zooms around the pointer; Alt zooms the level.
      ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
      ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
      if (hovered && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
      {
         if (io.KeyAlt)
            s.level = std::clamp(s.level * std::pow(1.15f, io.MouseWheel), 0.25f, 32.0f);
         else if (cmd)
            ZoomAround(mf, std::pow(0.85, (double)io.MouseWheel));
         else
         {
            const float d = io.MouseWheelH != 0.0f ? io.MouseWheelH : io.MouseWheel;
            s.viewStart -= (double)d * s.viewLen * 0.08;
            ClampView();
         }
      }

      int idx = -1, fidx = -1, cidx = -1;
      const int fade = hovered || active ? FadeHandleAt(g, io.MousePos, fidx) : -1;
      const int near = fade < 0 && (hovered || active) ? MarkerAt(g, io.MousePos.x, idx) : -1;
      const int curve = fade < 0 && near < 0 && hovered && io.KeyShift ? FadeCurveAt(g, io.MousePos, cidx) : -1;
      const bool inTabs = io.MousePos.y < g.mn.y + kTabH + tok::space_0_5;
      const bool dbl = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      // Shift on a cut (not the sample's start) stretches the slice before it instead of moving the cut.
      const bool stretchHere = near >= 0 && io.KeyShift && (near == 1 || idx > 0);
      if ((near >= 0 && hovered) || s.dragKind == 0 || s.dragKind == 1 || s.dragKind == 5)
         ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      else if (curve >= 0 || (s.dragKind >= 2 && s.dragKind <= 3 && (s.dragCurveOnly || io.KeyShift)))
         ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      else if ((fade >= 0 && hovered) || s.dragKind == 2 || s.dragKind == 3)
         ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      else if (s.dragKind == 4 && s.dragMoved)
         ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (hovered && fade >= 0 && s.dragKind < 0)
         HelpTip("%s", T("Drag: fade length; Shift-drag up or down (or on the curve): its shape"));
      else if (hovered && stretchHere && s.dragKind < 0)
         HelpTip("%s", T("Shift-drag: stretch or compact the slice (pitch kept)"));
      else if (hovered && near == 0 && idx > 0 && s.dragKind < 0)
         HelpTip("%s", T("Drag: move the cut; Shift-drag: stretch the slice; double-click: remove it"));
      else if (hovered && inTabs && near < 0 && s.dragKind < 0)
         HelpTip("%s", T("Click: place the playhead; double-click: a new slice here"));

      // A press starts a drag; nothing changes (and nothing goes to undo) until the pointer moves.
      const auto beginDrag = [&](int kind, int index)
      {
         s.dragKind = kind;
         s.dragIndex = index;
         s.dragX = io.MousePos.x;
         s.dragY = io.MousePos.y;
         s.dragMoved = false;
         s.dragSnap = Capture();
      };
      if (ImGui::IsItemActivated())
      {
         s.dragCurveOnly = false;
         s.dragClick = -1;
         if (fade >= 0 || curve >= 0)
         {
            beginDrag(fade >= 0 ? fade : curve, fade >= 0 ? fidx : cidx);
            s.dragCurveOnly = fade < 0;
            s.dragCurve = s.doc.slices[(size_t)s.dragIndex].p.fadeCurve;
         }
         else if (near >= 0 && dbl)
         {
            // Double-click a cut: it goes, the slice joins the one before (the first slice's start stays).
            if (near == 0 && idx > 0)
            {
               PushUndo();
               s.doc.Join(idx);
               s.doc.MarkHandEdited(true);
               SelectOnly(idx - 1);
               s.dirty = true;
            }
         }
         else if (near >= 0 && io.KeyShift && (near == 1 || idx > 0))
         {
            // Shift on a cut: the slice that ends there is stretched or compacted to the new length.
            const int j = near == 0 ? idx - 1 : s.doc.Count() - 1;
            beginDrag(5, j);
            if (!IsSel(s.doc.slices[(size_t)j].id))
               SelectOnly(j);
         }
         else if (near >= 0)
         {
            beginDrag(near, idx);
            if (near == 0 && !IsSel(s.doc.slices[(size_t)idx].id))
               SelectOnly(idx);
         }
         else if (dbl && inTabs)
            Split(GridFrame(mf)); // double-click above the wave: a new slice here
         else if (inTabs)
            PlaceHead(mf); // a click above the wave: the playhead goes there (silent, like the ruler)
         else if (s.tool == 1)
            Split(GridFrame(mf)); // the scissors
         else if (s.tool == 2)
         {
         } // the hand pans: nothing to select
         else if (!s.doc.Empty())
         {
            const int i = s.doc.IndexAt((int64_t)mf);
            const uint16_t id = s.doc.slices[(size_t)i].id;
            if (io.KeyShift && !s.sel.empty() && s.doc.IndexOfId(s.primary) >= 0)
            {
               // Shift: everything from the last slice picked to this one.
               const int a = std::min(i, s.doc.IndexOfId(s.primary)), b = std::max(i, s.doc.IndexOfId(s.primary));
               s.sel.clear();
               for (int k = a; k <= b; k++)
                  s.sel.push_back(s.doc.slices[(size_t)k].id); // `primary` stays the anchor
            }
            else if (cmd)
            {
               // Cmd (Ctrl): this one in or out, the others kept.
               if (IsSel(id))
                  s.sel.erase(std::find(s.sel.begin(), s.sel.end(), id));
               else
               {
                  s.sel.push_back(id);
                  s.primary = id;
               }
               PruneSelection();
            }
            else
            {
               // A press on a slice already in a selection keeps it, so the whole selection can be dragged; letting
               // go without a drag selects that slice alone.
               if (!IsSel(id))
                  SelectOnly(i);
               else if (s.sel.size() > 1)
                  s.dragClick = i;
               // A click only selects: sound comes from the transport (or Q), never from the pointer.
               // The block that moves: the selection when it runs unbroken and holds this slice, else this slice.
               const std::vector<int> sel = SelectedIndices();
               int first = i, last = i;
               if (IsSel(id) && !sel.empty() && sel.back() - sel.front() + 1 == (int)sel.size())
               {
                  first = sel.front();
                  last = sel.back();
               }
               beginDrag(4, first);
               s.dragLast = last;
               s.dropAt = -1;
            }
         }
      }
      if (active && s.dragKind >= 0 && !s.dragMoved && std::fabs(io.MousePos.x - s.dragX) + std::fabs(io.MousePos.y - s.dragY) > tok::sample_studio_wave_input_limit)
      {
         s.dragMoved = true;
         if (s.dragKind != 4 && s.dragSnap)
            PushUndo(std::move(*s.dragSnap));
         s.dragSnap.reset();
      }
      if (active && s.dragMoved && s.dragKind == 5 && s.dragIndex >= 0 && s.dragIndex < s.doc.Count())
      {
         // The cut follows the pointer in time as heard: the slice's new length over its source length is the Length.
         // The slice's start as heard does not move with this edit, so the ratio never chases the render.
         const int j = s.dragIndex;
         const int64_t srcLen = s.doc.EndOf(j) - s.doc.slices[(size_t)j].start;
         if (srcLen > 0 && (size_t)j < g.warped.size())
         {
            SliceParams& p = s.doc.slices[(size_t)j].p;
            // The border lands on the grid as heard when the magnet is on (Shift is this drag's own key, so it does not flip the snap).
            const double edge = (double)GridFrame(g.WAt(io.MousePos.x));
            const double want = (edge - g.warped[(size_t)j]) / (double)srcLen;
            p.lengthRatio = Mould((float)std::clamp(want, 0.25, 4.0));
            p.fitToGrid = false;
            if (p.stretchMode < 2)
               p.stretchMode = 3; // tonal: the length changes, the pitch does not
            s.dirty = true;
            // The playhead rides the border being dragged (as a DAW's warp marker does), so the edge is where it sits.
            s.headFrame = g.warped[(size_t)j] + (double)srcLen * (double)p.lengthRatio; // the ruler is in heard time
         }
      }
      if (active && s.dragKind == 5 && s.dragIndex >= 0 && s.dragIndex < s.doc.Count())
      {
         char buf[24];
         snprintf(buf, sizeof(buf), "%s", UiFmt::Ratio(s.doc.slices[(size_t)s.dragIndex].p.lengthRatio).c);
         // ui-content-begin: sample studio: the waveform selection
         ImGui::GetForegroundDrawList()->AddText(ImVec2(io.MousePos.x + tok::space_3_5, io.MousePos.y - tok::sample_studio_wave_input_gap), ImGui::GetColorU32(ImGuiCol_Text), buf);
         // ui-content-end
      }
      if (active && s.dragMoved && (s.dragKind == 0 || s.dragKind == 1))
      {
         int64_t f = (int64_t)std::llround(mf);
         if (s.snapGrid != io.KeyShift && s.doc.sampleBpm > 0.0f) // Shift flips the grid snap while dragging
            f = GridFrame(mf);
         if (s.dragKind == 0)
            s.doc.Move(s.dragIndex, f);
         else
            s.doc.MoveEnd(f);
         s.dirty = true;
      }
      if (active && s.dragMoved && s.dragKind >= 2 && s.dragKind <= 3 && s.dragIndex >= 0 && s.dragIndex < s.doc.Count())
      {
         SliceParams& p = s.doc.slices[(size_t)s.dragIndex].p;
         const int64_t a = s.doc.slices[(size_t)s.dragIndex].start, b = s.doc.EndOf(s.dragIndex);
         if (io.KeyShift || s.dragCurveOnly)
            p.fadeCurve = std::clamp(s.dragCurve + (io.MousePos.y - s.dragY) / tok::sample_studio_wave_input_ratio, -1.0f, 1.0f);
         else
         {
            // Length while Shift is up; the curve's drag starts again from here when Shift goes down.
            s.dragY = io.MousePos.y;
            s.dragCurve = p.fadeCurve;
            const double frames = s.dragKind == 2 ? mf - (double)a : (double)b - mf;
            const float ms = (float)(std::clamp(frames, 0.0, (double)(b - a)) / Sr() * 1000.0);
            (s.dragKind == 2 ? p.fadeInMs : p.fadeOutMs) = ms;
         }
         s.dirty = true;
      }
      if (active && s.dragMoved && s.dragKind == 4)
      {
         // The boundary nearest the pointer, from the first slice's start to the end marker.
         float best = FLT_MAX;
         s.dropAt = -1;
         for (int k = 0; k <= s.doc.Count(); k++)
         {
            const float x = g.XOf((double)(k < s.doc.Count() ? s.doc.slices[(size_t)k].start : s.doc.endFrame));
            if (const float d = std::fabs(x - io.MousePos.x); d < best)
            {
               best = d;
               s.dropAt = k;
            }
         }
         if (s.dropAt >= s.dragIndex && s.dropAt <= s.dragLast + 1)
            s.dropAt = -1; // where it already is
      }
      if (ImGui::IsItemDeactivated() && s.dragKind >= 0)
      {
         if (s.dragKind == 4)
         {
            if (s.dragMoved && s.dropAt >= 0)
            {
               const int n = s.dragLast - s.dragIndex + 1, at = s.dropAt > s.dragLast ? s.dropAt - n : s.dropAt;
               MoveSlices(s.dragIndex, s.dragLast, s.dropAt);
               s.sel.clear();
               for (int k = at; k < at + n; k++)
                  s.sel.push_back(s.doc.slices[(size_t)k].id);
               s.primary = s.sel.front();
            }
            else if (!s.dragMoved && s.dragClick >= 0 && s.dragClick < s.doc.Count())
               SelectOnly(s.dragClick);
         }
         else if (s.dragMoved && (s.dragKind == 0 || s.dragKind == 1))
         {
            // Land on a zero crossing near where it was let go (the grid stays within 32 frames of it).
            const bool grid = s.snapGrid != io.KeyShift && s.doc.sampleBpm > 0.0f;
            const int64_t at = s.dragKind == 0 ? s.doc.slices[(size_t)s.dragIndex].start : s.doc.endFrame;
            const int64_t z = SnapToZeroCrossing(s.src->l.data(), s.src->r.data(), Frames(), at, grid ? 32 : 64);
            if (s.dragKind == 0)
               s.doc.Move(s.dragIndex, z);
            else
               s.doc.MoveEnd(z);
            s.doc.MarkHandEdited(true);
            s.dirty = true;
         }
         else if (s.dragMoved)
         {
            s.doc.MarkHandEdited(true);
            s.dirty = true;
         }
         s.dragKind = -1;
         s.dropAt = -1;
         s.dragSnap.reset();
      }
      // Double-click a slice's body: its settings.
      if (dbl && near < 0 && fade < 0 && !inTabs && s.tool == 0 && !io.KeyShift && !cmd)
      {
         SelectOnly(s.doc.IndexAt((int64_t)mf));
         s.settingsOpen = true;
      }

      // Keys, while the pointer is over the waveform (the canvas's are off then: gSampleStudioClaimedKeys).
      if (!hovered || io.WantTextInput)
         return;
      auto Bare = [&io](Keymap::Act a) { return !io.KeyShift && !io.KeyAlt && Keymap::KeyPressed(a); };
      if (cmd && !io.KeyShift && Keymap::KeyPressed(Keymap::Act::Undo))
         Undo();
      else if (cmd && io.KeyShift && Keymap::KeyPressed(Keymap::Act::Redo))
         Redo();
      else if (cmd && Keymap::KeyPressed(Keymap::Act::Split))
         Split(GridFrame(mf));
      else if (cmd && Keymap::KeyPressed(Keymap::Act::Copy))
         CopySelected();
      else if (cmd && Keymap::KeyPressed(Keymap::Act::Cut))
      {
         CopySelected();
         DeleteSelected();
      }
      else if (cmd && Keymap::KeyPressed(Keymap::Act::Paste))
         Paste();
      else if (Keymap::KeyPressed(Keymap::Act::Duplicate) && (cmd ? !io.KeyShift : io.KeyShift) && !io.KeyAlt)
         DuplicateSelected(); // Shift+D or Cmd+D, as in the Piano Roll
      else if (!cmd && !io.KeyShift && !io.KeyAlt && Keymap::KeyPressed(Keymap::Act::TogglePlay))
         TogglePlay(); // Space plays and stops, as in the Piano Roll and the Timeline
      else if (cmd && Keymap::KeyPressed(Keymap::Act::SelectAllCmd))
      {
         s.sel.clear();
         for (const Slice& sl : s.doc.slices)
            s.sel.push_back(sl.id);
         if (!s.sel.empty())
            s.primary = s.sel.front();
      }
      else if (cmd)
         return;
      // The single-letter keys fire bare only: Shift+S is the Session panel's, not Solo.
      else if (Keymap::KeyPressed(Keymap::Act::Delete) || Keymap::KeyPressed(Keymap::Act::DeleteAlt))
         DeleteSelected();
      else if (Bare(Keymap::Act::SsJoin))
         JoinSelected();
      else if (Keymap::Cancel(false) || Bare(Keymap::Act::ToolSelect))
         s.tool = 0;
      else if (Bare(Keymap::Act::ToolBlade))
         s.tool = s.tool == 1 ? 0 : 1;
      else if (Bare(Keymap::Act::ToolHand))
         s.tool = s.tool == 2 ? 0 : 2;
      else if (Bare(Keymap::Act::FitViewF))
         ViewAll();
      else if (Keymap::KeyPressed(Keymap::Act::SsZoomSelection))
         io.KeyShift ? ViewAll() : ZoomToSelection();
      else if (Keymap::KeyPressed(Keymap::Act::ZoomIn, true) || Keymap::KeyPressed(Keymap::Act::ZoomInPad, true))
         ZoomAround(mf, 0.7);
      else if (Keymap::KeyPressed(Keymap::Act::ZoomOut, true) || Keymap::KeyPressed(Keymap::Act::ZoomOutPad, true))
         ZoomAround(mf, 1.0 / 0.7);
      // Shift+arrows mould the selected slices: right stretches them, left compacts them (their Length).
      else if (Keymap::KeyPressed(Keymap::Act::SsPrevSlice, true))
         io.KeyShift ? EditSelected([](SliceParams& p) { p.lengthRatio = Mould(p.lengthRatio / 1.05f); }) : SelectStep(-1);
      else if (Keymap::KeyPressed(Keymap::Act::SsNextSlice, true))
         io.KeyShift ? EditSelected([](SliceParams& p) { p.lengthRatio = Mould(p.lengthRatio * 1.05f); }) : SelectStep(1);
      else if (Bare(Keymap::Act::SsAudition))
         Audition(s.sel.empty() ? s.doc.IndexAt((int64_t)mf) : s.doc.IndexOfId(s.primary));
      else if (Bare(Keymap::Act::SsMute))
         EditSelected([](SliceParams& p) { p.mute = !p.mute; });
      else if (Bare(Keymap::Act::SsSolo))
         EditSelected([](SliceParams& p) { p.solo = !p.solo; });
      else if (Bare(Keymap::Act::SsReverse))
         EditSelected([](SliceParams& p) { p.reverse = !p.reverse; });
      else if (Bare(Keymap::Act::SsRecord))
         s.recording ? StopRecording(true) : StartRecording();
   }

   // The palette as the kit's colour dots (ColourChip::Dots), the first "by position"; a click colours the selection.
   // With rowLabels each row after the first sits behind an empty row label (the inspector grid). True when one was picked.
   bool SliceColours(int pi, int perRow, bool rowLabels)
   {
      Studio& s = S();
      constexpr int n = kPaletteSize + 1;
      ImU32 cols[n];
      const char* names[n];
      for (int i = 0; i < n; i++)
      {
         const int c = i - 1;
         const float h = (float)((c < 0 ? pi : c) % kPaletteSize) / (float)kPaletteSize;
         float r, gg, b;
         ImGui::ColorConvertHSVtoRGB(h, c < 0 ? 0.0f : tok::sample_studio_h_sat, tok::sample_studio_h_val, r, gg, b);
         cols[i] = ImGui::GetColorU32(ImVec4(r, gg, b, 1.0f));
         names[i] = c < 0 ? T("By position") : T("Slice colour");
      }
      const int selected = (pi >= 0 && pi < s.doc.Count()) ? s.doc.slices[(size_t)pi].colour + 1 : -1;
      int hit = -1;
      for (int off = 0; off < n; off += perRow)
      {
         if (off > 0 && rowLabels)
            SectionCard::RowLabel("");
         ImGui::PushID(off);
         const int k = ColourChip::Dots(cols + off, names + off, std::min(perRow, n - off), selected - off, perRow);
         ImGui::PopID();
         if (k >= 0)
            hit = off + k;
      }
      if (hit < 0)
         return false;
      PushUndo();
      for (int i : SelectedIndices())
         s.doc.slices[(size_t)i].colour = hit - 1;
      return true;
   }

   void DrawWaveContextMenu(double frame)
   {
      Studio& s = S();
      if (!MenuParts::BeginPopup("##studioWaveMenu"))
         return;
      const bool any = !s.sel.empty();
      if (MenuParts::Item(T("Copy"), Keymap::Text(Keymap::Act::Copy), false, any))
         CopySelected();
      if (MenuParts::Item(T("Paste at Playhead"), Keymap::Text(Keymap::Act::Paste), false, s.clip.has_value()))
         Paste();
      MenuParts::Separator();
      if (MenuParts::Item(T("Mute"), Keymap::Text(Keymap::Act::SsMute), false, any))
         EditSelected([](SliceParams& p) { p.mute = !p.mute; });
      if (MenuParts::Item(T("Solo"), Keymap::Text(Keymap::Act::SsSolo), false, any))
         EditSelected([](SliceParams& p) { p.solo = !p.solo; });
      if (MenuParts::Item(T("Reverse"), Keymap::Text(Keymap::Act::SsReverse), false, any))
         EditSelected([](SliceParams& p) { p.reverse = !p.reverse; });
      if (MenuParts::SubMenu(T("Colour"), any))
      {
         if (SliceColours(s.doc.IndexOfId(s.primary), 7, false))
            ImGui::CloseCurrentPopup();
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Play slice"), "Q", false, any))
      {
         SetStudioAudio(true); // asked for by name: the Studio's own audio comes on, as Space does
         Audition(s.doc.IndexOfId(s.primary));
      }
      // Slice >: the verbs that change where slices start and end, and the one that turns them into nodes.
      if (MenuParts::SubMenu(T("Slice")))
      {
         if (MenuParts::Item(T("Split here"), "Double-click top"))
            Split(GridFrame(frame));
         if (MenuParts::Item(T("Join"), Keymap::Text(Keymap::Act::SsJoin), false, any && s.doc.Count() > 1))
            JoinSelected();
         MenuParts::Separator();
         if (MenuParts::Item(T("Convert to node"), nullptr, false, any))
            SelectedToSamplers();
         MenuParts::EndMenu();
      }
      const bool showsAll = s.viewStart <= 0.0 && s.viewLen >= (double)std::max<int64_t>(1, Frames());
      // A selection that is the whole take, already in view, has nowhere to zoom.
      const std::vector<int> selIdx = SelectedIndices();
      const bool selIsAll = !selIdx.empty() && s.doc.slices[(size_t)selIdx.front()].start <= 0 && s.doc.EndOf(selIdx.back()) >= Frames();
      if (MenuParts::SubMenu(T("Zoom")))
      {
         if (MenuParts::Item(T("Zoom to selection"), Keymap::Text(Keymap::Act::SsZoomSelection), false, any && !(selIsAll && showsAll)))
            ZoomToSelection();
         if (MenuParts::Item(T("Zoom out"), "Shift+Z", false, !showsAll))
            ViewAll();
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Delete"), Keymap::Text(Keymap::Act::DeleteAlt), false, any && (int)s.sel.size() < s.doc.Count()))
         DeleteSelected();
      MenuParts::Separator();
      // Shows or hides the settings side, as its toolbar chip does.
      if (MenuParts::Item(T("Settings"), "Double-click", s.settingsOpen, any))
         s.settingsOpen = !s.settingsOpen;
      MenuParts::EndPopup();
   }

   // ui-content-begin: sample studio: the waveform and its overview are the sample
   void DrawWave(ImVec2 mn, ImVec2 size)
   {
      Studio& s = S();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 mx(mn.x + size.x, mn.y + size.y);
      if (s.recording)
      {
         // The take so far, drawn live: one min/max column per pixel across everything captured.
         ImGui::SetCursorScreenPos(mn);
         UiInteract::Hit("##studioWave", size);
         gSampleStudioClaimedKeys = ImGui::IsItemHovered() && !ImGui::GetIO().WantTextInput;
         FieldWell::Draw(dl, mn, mx, false, false);
         const float mid = (mn.y + mx.y) * 0.5f, amp = (mx.y - mn.y) * tok::sample_studio_amp_ratio;
         const size_t n = s.recL.size();
         const int cols = std::max(1, (int)size.x);
         const ImU32 col = tok::U32(tok::action_record, CategoryColors::IsThemeLight());
         float peak = 0.0f;
         for (int x = 0; x < cols && n > 0; x++)
         {
            const size_t a = n * (size_t)x / (size_t)cols, b = std::max(a + 1, n * (size_t)(x + 1) / (size_t)cols);
            float lo = 0.0f, hi = 0.0f;
            for (size_t i = a; i < b && i < n; i += std::max<size_t>(1, (b - a) / 64))
            {
               lo = std::min(lo, s.recL[i]);
               hi = std::max(hi, s.recL[i]);
            }
            peak = std::max(peak, std::max(hi, -lo));
            dl->AddLine(ImVec2(mn.x + (float)x + tok::px_align, mid - hi * amp), ImVec2(mn.x + (float)x + tok::px_align, mid - lo * amp + tok::space_0_25), col);
         }
         dl->AddLine(ImVec2(mn.x, mid), ImVec2(mx.x, mid), ImGui::GetColorU32(ImGuiCol_TextDisabled, tok::sample_studio_wave_color_alpha_mul_md));
         const double secs = (double)n / (AudioEngine::Instance().SampleRate() > 0.0 ? AudioEngine::Instance().SampleRate() : kRate);
         char buf[160];
         if (!s.recErr.empty())
            snprintf(buf, sizeof buf, "%s", s.recErr.c_str());
         else if (!Platform::AudioInputCaptureIsRunning())
            snprintf(buf, sizeof buf, "%s", T("Waiting for the audio input (allow the microphone if macOS asks)"));
         else
            snprintf(buf, sizeof buf, "%s %d:%s", T("Recording"), (int)secs / 60, UiFmt::SecField1(std::fmod(secs, 60.0)).c);
         dl->AddText(ImVec2(mn.x + tok::space_3, mn.y + tok::space_2), ImGui::GetColorU32(ImGuiCol_Text), buf);
         return;
      }
      if (!s.src)
      {
         ImGui::SetCursorScreenPos(mn);
         UiInteract::Hit("##studioWave", size);
         gSampleStudioClaimedKeys = false;
         FieldWell::Draw(dl, mn, mx, false, false);
         if (s.busy)
         {
            const float f = std::clamp(s.gen->Progress(), 0.0f, 1.0f);
            dl->AddRectFilled(ImVec2(mn.x, mx.y - tok::space_0_5), ImVec2(mn.x + size.x * f, mx.y), ImGui::GetColorU32(AccentEmphasisSelected()));
         }
         const char* hint = T("Generate a take, open a file, or drop a sample here");
         const ImVec2 ts = ImGui::CalcTextSize(hint);
         dl->AddText(ImVec2((mn.x + mx.x - ts.x) * 0.5f, (mn.y + mx.y - ts.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
         return;
      }
      EnsurePeaks();
      ClampView();

      DrawOverview(dl, mn, ImVec2(mx.x, mn.y + kOverviewH));
      WaveGeom g;
      g.mn = ImVec2(mn.x, mn.y + kOverviewH + kRulerH + tok::space_0_5);
      g.mx = mx;
      g.Build();
      DrawRuler(dl, ImVec2(mn.x, mn.y + kOverviewH + 1.0f), ImVec2(mx.x, mn.y + kOverviewH + kRulerH + 1.0f), g);

      ImGui::SetCursorScreenPos(g.mn);
      UiInteract::Hit("##studioWave", ImVec2(size.x, g.mx.y - g.mn.y));
      gSampleStudioClaimedKeys = ImGui::IsItemHovered() && !ImGui::GetIO().WantTextInput;
      const double menuFrame = g.FrameAt(ImGui::GetIO().MousePos.x);
      if (MenuParts::ContextClicked())
      {
         const int i = s.doc.IndexAt((int64_t)menuFrame);
         if (!IsSel(s.doc.slices[(size_t)i].id))
            SelectOnly(i);
         ImGui::OpenPopup("##studioWaveMenu");
      }
      HandleWaveInput(g);
      static double sMenuFrame = 0.0;
      if (MenuParts::ContextClicked())
         sMenuFrame = menuFrame;
      // MENUALIVETEST: a right-click in the middle of the view, as above.
      if (s.doc.Count() > 0 && MenuParts::TestOpen("##studioWaveMenu"))
      {
         sMenuFrame = s.viewStart + s.viewLen * 0.37;
         const int i = s.doc.IndexAt((int64_t)sMenuFrame);
         if (!IsSel(s.doc.slices[(size_t)i].id))
            SelectOnly(i);
         ImGui::OpenPopup("##studioWaveMenu");
      }
      DrawWaveContextMenu(sMenuFrame);

      FieldWell::Draw(dl, g.mn, g.mx, false, false);
      dl->PushClipRect(g.mn, g.mx, true);
      const float w = g.mx.x - g.mn.x, top = g.mn.y + kTabH, mid = (top + g.mx.y) * 0.5f, amp = (g.mx.y - top) * tok::sample_studio_wave_scale * s.level;
      const int64_t n = Frames();

      // Slice regions: a wash in the slice's colour, stronger when selected.
      for (int i = 0; i < s.doc.Count(); i++)
      {
         const float xa = g.XOf((double)s.doc.slices[(size_t)i].start), xb = g.XOf((double)s.doc.EndOf(i));
         if (xb < g.mn.x || xa > g.mx.x)
            continue;
         const bool sel = IsSel(s.doc.slices[(size_t)i].id);
         dl->AddRectFilled(ImVec2(xa, top), ImVec2(xb, g.mx.y), SliceColour(s.doc, i, sel ? tok::sample_studio_slice_colour_alpha_sm : tok::sample_studio_slice_colour_alpha_xs));
      }
      // Outside the start and end markers: dimmed.
      const ImU32 shade = ImGui::GetColorU32(ImGuiCol_WindowBg, tok::sample_studio_shade_color_alpha_mul);
      dl->AddRectFilled(ImVec2(g.mn.x, top), ImVec2(std::max(g.mn.x, g.XOf((double)s.doc.StartFrame())), g.mx.y), shade);
      dl->AddRectFilled(ImVec2(std::min(g.mx.x, g.XOf((double)s.doc.endFrame)), top), ImVec2(g.mx.x, g.mx.y), shade);

      // Beat grid, when the sample has a tempo and the beats are far enough apart.
      if (s.doc.sampleBpm > 0.0f)
      {
         const double fpb = FramesPerBeat(), pxPerBeat = fpb / (g.w1 - g.w0) * w;
         const double step = pxPerBeat > 40.0 ? 0.25 : pxPerBeat > 8.0 ? 1.0 : 4.0;
         if (pxPerBeat * step > 6.0)
            for (double b = std::ceil(g.w0 / fpb / step) * step; b * fpb < g.w1; b += step)
            {
               const float x = g.XOfW(b * fpb);
               const bool bar = std::fabs(std::fmod(b, 4.0)) < 1e-6, beat = std::fabs(b - std::round(b)) < 1e-6;
               dl->AddLine(ImVec2(x, top), ImVec2(x, g.mx.y), ImGui::GetColorU32(ImGuiCol_TextDisabled, bar ? tok::sample_studio_wave_color_alpha_mul_lg : beat ? tok::sample_studio_wave_color_alpha_mul_xs : tok::sample_studio_wave_color_alpha_mul_xxs));
            }
      }
      dl->AddLine(ImVec2(g.mn.x, mid), ImVec2(g.mx.x, mid), ImGui::GetColorU32(ImGuiCol_TextDisabled, tok::sample_studio_wave_color_alpha_mul_sm));

      // The waveform: min/max columns, a line through the samples when zoomed in, dots on them when deeper still.
      const double fpp = s.viewLen / w;
      const ImU32 waveCol = ImGui::GetColorU32(ImGuiCol_Text, tok::sample_studio_wave_col_color_alpha_mul), mutedCol = ImGui::GetColorU32(ImGuiCol_TextDisabled, tok::alpha_disabled);
      const bool anySolo = s.doc.AnySolo();
      // The source frame drawn at `f`: a reversed slice shows back to front. Outside the slices (before the start
      // marker, past the end one) the source shows as it is.
      const auto Mirror = [&](int64_t f)
      {
         const int i = s.doc.IndexAt(f);
         const Slice& sl = s.doc.slices[(size_t)i];
         if (!sl.p.reverse || f < sl.start || f >= s.doc.EndOf(i))
            return f;
         return std::clamp<int64_t>(sl.start + s.doc.EndOf(i) - 1 - f, sl.start, s.doc.EndOf(i) - 1);
      };
      const auto audible = [&](int64_t f)
      {
         const int i = s.doc.IndexAt(f);
         const SliceParams& p = s.doc.slices[(size_t)i].p;
         return f >= s.doc.StartFrame() && f < s.doc.endFrame && !p.mute && (!anySolo || p.solo);
      };
      // The render, when it is of this source: stretch, pitch, transient shaping and the rest show as heard. Edits
      // since it was made scale it by the change in level until the next one lands.
      const bool useHeard = s.heard && !s.heard->laidMono.empty() && s.heardSrc.lock() == s.src && s.heardDoc.Count() > 0;
      if (fpp > 1.5)
      {
         for (int x = 0; x < (int)w; x++)
         {
            const int64_t a = (int64_t)g.FrameAt(g.mn.x + (float)x), b = (int64_t)g.FrameAt(g.mn.x + (float)(x + 1));
            if (a >= n)
               break;
            float lo, hi;
            const int64_t m = (a + b) / 2;
            const float k = LevelAt(s.doc.IndexAt(a), m);
            const bool inside = m >= s.heardDoc.StartFrame() && m < s.heardDoc.endFrame;
            const int hi0 = useHeard && inside ? s.heardDoc.IndexAt(m) : -1;
            const float was = hi0 >= 0 ? LevelAt(s.heardDoc, hi0, m) : 0.0f;
            // A muted (or soloed-out) slice keeps its wave, faded: the render of it is silence.
            if (hi0 >= 0 && was > 1e-3f && audible(a))
            {
               double la = SourceToLaid(s.heardDoc, *s.heard, a), lb = SourceToLaid(s.heardDoc, *s.heard, std::max(a + 1, b));
               // SourceToLaid gives where a frame is heard; a reversed slice is drawn as it plays, back to front.
               if (s.heardDoc.slices[(size_t)hi0].p.reverse && (size_t)hi0 + 1 < s.heard->outStart.size())
               {
                  const double o = (double)(s.heard->outStart[(size_t)hi0] + s.heard->outStart[(size_t)hi0 + 1]);
                  la = o - la;
                  lb = o - lb;
               }
               if (la > lb)
                  std::swap(la, lb);
               LaidMinMax((int64_t)la, std::max((int64_t)la + 1, (int64_t)std::ceil(lb)), lo, hi);
               const float r = std::clamp(k / was, 0.0f, tok::sample_studio_wave_hi);
               lo *= r;
               hi *= r;
            }
            else
            {
               // A column stops at its slice's end so a reversed slice does not mirror its neighbour. Past the end
               // marker there is no slice to stop at: clamping there made every column span back to the marker,
               // and the wave turned into a solid block.
               const int ia = s.doc.IndexAt(a);
               const int64_t stop = a < s.doc.EndOf(ia) ? s.doc.EndOf(ia) : n;
               const int64_t ma = Mirror(a), mb = Mirror(std::min(std::max(a + 1, b), stop) - 1);
               RangeMinMax(std::min(ma, mb), std::max(ma, mb) + 1, lo, hi);
               // The slice's gain and fades show at once, before the render lands.
               lo *= k;
               hi *= k;
            }
            const float px = g.mn.x + (float)x + tok::px_align;
            dl->AddLine(ImVec2(px, mid - hi * amp), ImVec2(px, mid - lo * amp + tok::space_0_25), audible(a) ? waveCol : mutedCol);
         }
      }
      else
      {
         const int64_t a = std::max<int64_t>(0, (int64_t)s.viewStart - 1), b = std::min<int64_t>(n, (int64_t)(s.viewStart + s.viewLen) + 2);
         ImVec2 prev;
         for (int64_t f = a; f < b; f++)
         {
            const size_t mf0 = (size_t)Mirror(f);
            const float v = 0.5f * (s.src->l[mf0] + s.src->r[mf0]) * LevelAt(s.doc.IndexAt(f), f);
            const ImVec2 p(g.XOf((double)f), mid - v * amp);
            const ImU32 c = audible(f) ? waveCol : mutedCol;
            if (f > a)
               dl->AddLine(prev, p, c, tok::sample_studio_wave_stroke);
            if (fpp < 0.25)
               dl->AddCircleFilled(p, tok::sample_studio_wave_r, c);
            prev = p;
         }
      }

      // Slice markers: a line in the slice's colour and a numbered tab; the sample's start and end in the accent.
      const ImU32 acc = ImGui::GetColorU32(AccentEmphasisSelected());
      for (int i = 0; i < s.doc.Count(); i++)
      {
         const float x = g.XOf((double)s.doc.slices[(size_t)i].start);
         const float xn = g.XOf((double)s.doc.EndOf(i));
         if (xn < g.mn.x || x > g.mx.x)
            continue;
         const bool sel = IsSel(s.doc.slices[(size_t)i].id);
         const ImU32 c = i == 0 ? acc : SliceColour(s.doc, i);
         dl->AddLine(ImVec2(x, g.mn.y), ImVec2(x, g.mx.y), c, sel || i == 0 ? tok::sample_studio_line_stroke_md : tok::sample_studio_line_stroke_sm);
         const std::string lab = SliceLabel(s.doc, i);
         const ImVec2 ts = ImGui::CalcTextSize(lab.c_str());
         const float tabW = std::min(ts.x + tok::space_2, std::max(tok::sample_studio_tab_w_min, xn - x - 1.0f));
         dl->AddRectFilled(ImVec2(x, g.mn.y), ImVec2(x + tabW, g.mn.y + kTabH), SliceColour(s.doc, i, sel ? tok::sample_studio_slice_colour_alpha_lg : tok::sample_studio_slice_colour_alpha_md), tok::radius_cell);
         dl->PushClipRect(ImVec2(x, g.mn.y), ImVec2(x + tabW, g.mn.y + kTabH), true);
         dl->AddText(ImVec2(x + tok::space_1, g.mn.y + (kTabH - ts.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_WindowBg), lab.c_str());
         dl->PopClipRect();
         const SliceParams& p = s.doc.slices[(size_t)i].p;
         // Small state letters after the tab: muted, solo, reversed, stretched.
         std::string flags;
         if (p.mute)
            flags += "M ";
         if (p.solo)
            flags += "S ";
         if (p.reverse)
            flags += "R ";
         if (p.lengthRatio != 1.0f)
            flags += "T ";
         if (!flags.empty() && xn - x - tabW > tok::sample_studio_wave_limit)
            dl->AddText(ImVec2(x + tabW + tok::space_0_75, g.mn.y), ImGui::GetColorU32(ImGuiCol_TextDisabled), flags.c_str());
      }
      {
         const float x = g.XOf((double)s.doc.endFrame);
         dl->AddLine(ImVec2(x, g.mn.y), ImVec2(x, g.mx.y), acc, tok::sample_studio_line_stroke_md);
         dl->AddTriangleFilled(ImVec2(x, g.mn.y), ImVec2(x - tok::space_2, g.mn.y), ImVec2(x, g.mn.y + tok::space_2), acc);
      }

      // Fades: the curve over each slice that has one, and handles at the slice's top corners (hovered or selected
      // slices, and any with a fade) to drag the length; Shift bends the curve.
      {
         int hoverFade = -1, hoverIdx = -1;
         const bool overWave = ImGui::IsMouseHoveringRect(g.mn, g.mx);
         if (overWave)
            hoverFade = FadeHandleAt(g, ImGui::GetIO().MousePos, hoverIdx);
         const int hoverSlice = overWave ? s.doc.IndexAt((int64_t)g.FrameAt(ImGui::GetIO().MousePos.x)) : -1;
         const float hy = top + kFadeHandleY, bottom = g.mx.y - 1.0f;
         for (int i = 0; i < s.doc.Count(); i++)
         {
            const int64_t a = s.doc.slices[(size_t)i].start, b = s.doc.EndOf(i);
            const float xa = g.XOf((double)a), xb = g.XOf((double)b);
            if (xb < g.mn.x || xa > g.mx.x || xb - xa < 16.0f)
               continue;
            const SliceParams& p = s.doc.slices[(size_t)i].p;
            const float e = std::pow(2.0f, 2.0f * std::clamp(p.fadeCurve, -1.0f, 1.0f));
            const int64_t fi = FadeFrames(i, true), fo = FadeFrames(i, false);
            const ImU32 c = SliceColour(s.doc, i, 0.95f), cl = SliceColour(s.doc, i, 0.45f);
            const auto curve = [&](float x0, float x1, bool in)
            {
               ImVec2 prev;
               for (int k = 0; k <= 24; k++)
               {
                  const float u = (float)k / 24.0f;
                  const float env = std::pow(in ? u : 1.0f - u, e);
                  const ImVec2 pt(x0 + (x1 - x0) * u, bottom - (bottom - hy) * env);
                  if (k > 0)
                     dl->AddLine(prev, pt, cl, tok::sample_studio_line_stroke_sm);
                  prev = pt;
               }
            };
            if (fi > 0)
               curve(xa, g.XOf((double)(a + fi)), true);
            if (fo > 0)
               curve(g.XOf((double)(b - fo)), xb, false);
            const bool show = fi > 0 || fo > 0 || i == hoverSlice || IsSel(s.doc.slices[(size_t)i].id) || (s.dragKind >= 2 && s.dragIndex == i);
            if (!show)
               continue;
            for (int h = 2; h <= 3; h++)
            {
               const float x = h == 2 ? g.XOf((double)(a + fi)) : g.XOf((double)(b - fo));
               const bool hot = (hoverFade == h && hoverIdx == i) || (s.dragKind == h && s.dragIndex == i);
               const float r = hot ? tok::sample_studio_r : tok::sample_studio_wave_r_lg;
               dl->AddRectFilled(ImVec2(x - r, hy - r), ImVec2(x + r, hy + r), hot ? ImGui::GetColorU32(ImGuiCol_Text) : c, tok::sample_studio_wave_radius);
            }
         }
      }
      // Slices being dragged: their span lifted, and a line where they would land.
      if (s.dragKind == 4 && s.dragMoved && s.dragIndex >= 0 && s.dragLast < s.doc.Count())
      {
         const float xa = g.XOf((double)s.doc.slices[(size_t)s.dragIndex].start), xb = g.XOf((double)s.doc.EndOf(s.dragLast));
         dl->AddRect(ImVec2(xa, top), ImVec2(xb, g.mx.y), ImGui::GetColorU32(ImGuiCol_Text, tok::sample_studio_wave_color_alpha_mul_xl), tok::sample_studio_outline_radius, 0, tok::sample_studio_outline_stroke);
         if (s.dropAt >= 0)
         {
            const float x = g.XOf((double)(s.dropAt < s.doc.Count() ? s.doc.slices[(size_t)s.dropAt].start : s.doc.endFrame));
            dl->AddLine(ImVec2(x, g.mn.y), ImVec2(x, g.mx.y), ImGui::GetColorU32(ImGuiCol_Text), tok::sample_studio_line_stroke_lg);
         }
      }
      // The scissors: where a click cuts.
      if (s.tool == 1 && ImGui::IsMouseHoveringRect(g.mn, g.mx))
      {
         const float x = g.XOf((double)GridFrame(g.FrameAt(ImGui::GetIO().MousePos.x)));
         for (float y = g.mn.y; y < g.mx.y; y += 6.0f)
            dl->AddLine(ImVec2(x, y), ImVec2(x, std::min(g.mx.y, y + tok::space_0_75)), ImGui::GetColorU32(ImGuiCol_Text), tok::sample_studio_line_stroke_sm);
      }

      // The hand: drag the wave to pan; the pointer shows the active tool.
      if (ImGui::IsMouseHoveringRect(g.mn, g.mx))
      {
         if (s.tool == 2)
         {
            ToolCursor::Badge(IconsInfinite::Hand);
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) && g.mx.x > g.mn.x)
            {
               s.viewStart -= (double)ImGui::GetIO().MouseDelta.x / (double)(g.mx.x - g.mn.x) * s.viewLen;
               ClampView();
            }
         }
         else if (s.tool == 1)
            ToolCursor::Badge(IconsInfinite::Scissors);
      }

      // Playhead: the transport's place in the edit as heard, mapped back onto the source.
      float headX = -1.0f;
      const float u = AudioEngine::Instance().StudioLoop().Phase();
      if (u >= 0.0f && s.heard && s.heard->laidFrames > 0)
      {
         double k = u;
         if (s.heard->bounced)
            k = k < 0.5 ? k * 2.0 : 2.0 - k * 2.0;
         if (s.doc.wide.reverse)
            k = 1.0 - k;
         headX = g.XOfW((double)s.doc.StartFrame() + k * (double)s.heard->laidFrames);
      }
      else if (s.headFrame >= 0.0)
         headX = g.XOfW(s.headFrame);
      if (s.job || s.onsetJob || s.busy)
         dl->AddRectFilled(ImVec2(g.mn.x, g.mx.y - tok::space_0_5), ImVec2(g.mn.x + w * (s.busy ? std::clamp(s.gen->Progress(), 0.0f, 1.0f) : 1.0f), g.mx.y),
                           AccentU32(s.busy ? 1.0f : tok::sample_studio_accent_alpha_md));
      dl->PopClipRect();
      // Over the ruler too, so it sits on the same mark in all three panels.
      const float rulerTop = mn.y + kOverviewH + 1.0f;
      TimeRuler::Playhead(dl, headX, rulerTop, g.mx.y, g.mn.x, g.mx.x);
      if (s.scrubFrame >= 0.0)
         TimeRuler::Playhead(dl, g.XOfW(s.scrubFrame), rulerTop, g.mx.y, g.mn.x, g.mx.x, true);
   }
   // ui-content-end

   // ---- the inspector ----

   // Tracks whether any widget in a block was grabbed or changed, so one undo step covers one gesture.
   struct EditTrack
   {
      bool activated = false, changed = false;
      void Item()
      {
         activated |= ImGui::IsItemActivated();
         changed |= ImGui::IsItemEdited();
      }
      void Changed(bool c)
      {
         activated |= c;
         changed |= c;
      }
   };

   // One step per edit: `before` is held from the grab and recorded on the first real change, so a click that
   // changes nothing adds no step.
   void PushOnFirstChange(std::optional<Snapshot>& grab, const EditTrack& t, const Snapshot& before, bool differs)
   {
      if (t.activated)
         grab = before;
      if ((t.changed || differs) && grab)
      {
         PushUndo(std::move(*grab));
         grab.reset();
      }
   }

   void Row(const char* label, float fieldW)
   {
      SectionCard::RowLabel(label);
      ImGui::SetNextItemWidth(fieldW);
   }

   bool ComboRow(const char* label, const char* id, int& cur, const std::vector<const char*>& items, float fieldW)
   {
      Row(label, fieldW);
      bool changed = false;
      if (MenuParts::BeginCombo(id, items[(size_t)std::clamp(cur, 0, (int)items.size() - 1)]))
      {
         for (int i = 0; i < (int)items.size(); i++)
            if (MenuParts::Choice(items[(size_t)i], i == cur) && i != cur)
            {
               cur = i;
               changed = true;
            }
         MenuParts::EndCombo();
      }
      return changed;
   }

   void DrawSliceInspector(float fieldW)
   {
      Studio& s = S();
      const int pi = s.doc.IndexOfId(s.primary);
      if (pi < 0)
         return;
      Slice& primary = s.doc.slices[(size_t)pi];
      const SliceParams before = primary.p;
      SliceParams e = before;
      const Snapshot snap = Capture();
      EditTrack t;

      SectionCard::Begin(T("Slice"));
      if (s.sel.size() == 1)
      {
         Row(T("Name"), fieldW);
         std::string name = primary.name;
         if (FieldWell::InputText("##sliceName", &name))
            primary.name = name;
         t.Item();
      }
      SectionCard::RowLabel(T("Colour"));
      SliceColours(pi, 7, true);
      SectionCard::RowLabel("");
      if (ActionButton::Draw(L("Convert to node##sliceToSampler"), ImVec2(fieldW, 0.0f)))
         SelectedToSamplers();
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("A Sampler on the canvas holding this slice as you hear it"));

      SectionCard::Begin(T("Level"));
      Row(T("Gain"), fieldW);
      FieldWell::Slider("##sliceGain", &e.gainDb, params::sample_studio::gain_db_lo, params::sample_studio::gain_db_hi, "%+.1f dB");
      t.Item();
      Row(T("Pan"), fieldW);
      FieldWell::Slider("##slicePan", &e.pan, -1.0f, 1.0f, "%+.2f");
      t.Item();
      {
         bool m = e.mute, so = e.solo;
         SectionCard::RowLabel(T("Play"));
         if (AudioToggleButton(L("Mute##sliceMute"), &m, fieldW / tok::sample_studio_slice_inspector_ratio - 3.0f, 0.0f))
            t.Changed(true);
         FormParts::Inline(0.0f, tok::sample_studio_slice_inspector_inline_layout);
         if (AudioToggleButton(L("Solo##sliceSolo"), &so, fieldW / tok::sample_studio_slice_inspector_ratio - 3.0f, 0.0f))
            t.Changed(true);
         FormParts::Inline(0.0f, tok::sample_studio_slice_inspector_inline_layout);
         bool rv = e.reverse;
         if (AudioToggleButton(L("Rev##sliceRev"), &rv, fieldW / tok::sample_studio_slice_inspector_ratio, 0.0f))
            t.Changed(true);
         e.mute = m;
         e.solo = so;
         e.reverse = rv;
      }

      SectionCard::Begin(T("Pitch"));
      Row(T("Pitch"), fieldW);
      if (FieldWell::Slider("##slicePitch", &e.pitchSt, params::sample_studio::pitch_st_lo, params::sample_studio::pitch_st_hi, "%+.0f st"))
         e.pitchSt = std::round(e.pitchSt);
      t.Item();
      Row(T("Fine"), fieldW);
      FieldWell::Slider("##sliceFine", &e.fineCt, params::sample_studio::fine_ct_lo, params::sample_studio::fine_ct_hi, "%+.0f ct");
      t.Item();

      SectionCard::Begin(T("Time"));
      {
         static const std::vector<const char*> modes = { "off", "repitch", "beats", "tonal" };
         t.Changed(ComboRow(T("Stretch"), "##sliceStretch", e.stretchMode, modes, fieldW));
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("The slice keeps its span: Length plays it slower (cut at the slice's end) or faster (then silence, or Fill). Off: no stretch; repitch: moves the pitch too; beats and tonal: same pitch. Shift+Left/Right on the wave moulds the selected slices"));
      }
      Row(T("Length"), fieldW);
      FieldWell::Slider("##sliceLen", &e.lengthRatio, params::sample_studio::length_ratio_lo, params::sample_studio::length_ratio_hi, "%.2fx", ImGuiSliderFlags_Logarithmic);
      t.Item();
      SectionCard::RowLabel(T("Grid"));
      {
         bool fit = e.fitToGrid;
         if (FormParts::Checkbox(T("Fit to 16ths"), &fit))
            t.Changed(true);
         e.fitToGrid = fit;
      }
      {
         static const std::vector<const char*> loops = { "off", "forward", "ping-pong" };
         Ui::BeginDisabled(e.lengthRatio >= 1.0f);
         t.Changed(ComboRow(T("Fill"), "##sliceLoop", e.loopMode, loops, fieldW));
         Ui::EndDisabled();
      }

      SectionCard::Begin(T("Shape"));
      Row(T("Transient"), fieldW);
      FieldWell::Slider("##sliceTrans", &e.transient, -1.0f, 1.0f, "%+.2f");
      t.Item();
      Row(T("Decay"), fieldW);
      FieldWell::Slider("##sliceDecay", &e.decay, -1.0f, 1.0f, "%+.2f");
      t.Item();

      SectionCard::Begin(T("Fade"));
      Row(T("In"), fieldW);
      FieldWell::Slider("##sliceFadeIn", &e.fadeInMs, params::sample_studio::fade_in_ms_lo, params::sample_studio::fade_in_ms_hi, "%.0f ms");
      t.Item();
      Row(T("Out"), fieldW);
      FieldWell::Slider("##sliceFadeOut", &e.fadeOutMs, params::sample_studio::fade_out_ms_lo, params::sample_studio::fade_out_ms_hi, "%.0f ms");
      t.Item();
      Row(T("Curve"), fieldW);
      FieldWell::Slider("##sliceFadeCurve", &e.fadeCurve, -1.0f, 1.0f, "%+.2f");
      t.Item();

      {
         static const std::vector<const char*> groups = { "none", "1", "2", "3", "4", "5", "6", "7", "8" };
         SectionCard::Begin(T("Choke"));
         t.Changed(ComboRow(T("Group"), "##sliceChoke", e.choke, groups, fieldW));
      }

      static std::optional<Snapshot> sGrab;
      PushOnFirstChange(sGrab, t, snap, e != before);
      if (t.changed || e != before)
      {
         for (int i : SelectedIndices())
            CopyChangedFields(before, e, s.doc.slices[(size_t)i].p);
         s.dirty = true;
      }
   }

   void DrawSampleInspector(float fieldW)
   {
      Studio& s = S();
      SampleWide& w = s.doc.wide;
      const SampleWide before = w;
      const Snapshot snap = Capture();
      EditTrack t;

      SectionCard::Begin(T("Pitch"));
      Row(T("Pitch"), fieldW);
      if (FieldWell::Slider("##studiopitch", &w.pitch, params::sample_studio::pitch_lo, params::sample_studio::pitch_hi, "%+.0f st"))
         w.pitch = std::round(w.pitch);
      t.Item();
      Row(T("Fine"), fieldW);
      FieldWell::Slider("##studiofine", &w.fine, params::sample_studio::fine_lo, params::sample_studio::fine_hi, "%+.0f ct");
      t.Item();

      SectionCard::Begin(T("Speed"));
      Row(T("Speed"), fieldW);
      FieldWell::Slider("##studiospeed", &w.speed, params::sample_studio::speed_lo, params::sample_studio::speed_hi, "%.2fx", ImGuiSliderFlags_Logarithmic);
      t.Item();

      SectionCard::Begin(T("Fade"));
      Row(T("In"), fieldW);
      FieldWell::Slider("##studiofadein", &w.fadeInMs, params::sample_studio::fade_in_ms_2_lo, params::sample_studio::fade_in_ms_2_hi, "%.0f ms");
      t.Item();
      Row(T("Out"), fieldW);
      FieldWell::Slider("##studiofadeout", &w.fadeOutMs, params::sample_studio::fade_out_ms_2_lo, params::sample_studio::fade_out_ms_2_hi, "%.0f ms");
      t.Item();

      SectionCard::Begin(T("Level"));
      Row(T("Gain"), fieldW);
      FieldWell::Slider("##studiogain", &w.gainDb, params::sample_studio::gain_db_2_lo, params::sample_studio::gain_db_2_hi, "%+.1f dB");
      t.Item();
      SectionCard::RowLabel("");
      if (ActionButton::Draw(L("Normalise##studioNorm"), ImVec2(fieldW, 0.0f)))
         Normalise();
      if (ImGui::IsItemHovered())
         HelpTip("%s", T("Set the gain so the edit peaks at -0.3 dB"));

      static std::optional<Snapshot> sGrab;
      PushOnFirstChange(sGrab, t, snap, !(w == before));
      if (t.changed || !(w == before))
         s.dirty = true;

      // The project's key and scale, which "snap to scale" follows (the same values as the top bar's key).
      SectionCard::Begin(TC("Music", "Scale"));
      {
         Transport& tr = Transport::Instance();
         static const char* const keys[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
         const std::vector<std::string>& scales = MusicTime::ScaleTypeList();
         Ui::BeginDisabled(!s.followScale);
         Row(T("Key"), fieldW);
         if (MenuParts::BeginCombo("##studiokey", keys[std::clamp(tr.Key(), 0, 11)]))
         {
            for (int i = 0; i < 12; i++)
               if (MenuParts::Choice(keys[i], i == tr.Key()))
                  tr.SetKey(i);
            MenuParts::EndCombo();
         }
         Row(TC("Music", "Scale"), fieldW);
         const int sc = std::clamp(tr.Scale(), 0, (int)scales.size() - 1);
         if (MenuParts::BeginCombo("##studioscale", scales[(size_t)sc].c_str()))
         {
            for (int i = 0; i < (int)scales.size(); i++)
               if (MenuParts::Choice(scales[(size_t)i].c_str(), i == sc))
                  tr.SetScale(i);
            MenuParts::EndCombo();
         }
         Ui::EndDisabled();
      }
   }

   void DrawSettings(float panelW)
   {
      Studio& s = S();
      PushDockedPanelStyle(/*isChild=*/true);
      const ImVec2 savedPad = ImGui::GetStyle().WindowPadding;
      ImGui::GetStyle().WindowPadding = ImVec2(tok::space_3, tok::space_3);
      ImGui::BeginChild("##studiosettings_child", ImVec2(panelW, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, 0);
      ImGui::GetStyle().WindowPadding = savedPad;
      PopDockedPanelStyle();
      UiDensity::Compact compact;
      SectionCard::BeginWindow();
      const float availW = Ui::AvailW();
      const float fieldW = std::max(tok::sample_studio_field_w_min, availW - SectionCard::LabelW());

      PruneSelection();
      char title[64];
      if (s.sel.empty())
         snprintf(title, sizeof(title), "%s", T("Sample"));
      else if (s.sel.size() == 1)
         snprintf(title, sizeof(title), "%s %s", T("Slice"), SliceLabel(s.doc, s.doc.IndexOfId(s.primary)).c_str());
      else
         snprintf(title, sizeof(title), "%d %s", (int)s.sel.size(), T("slices"));
      SectionCard::Title(title);
      FormParts::Inline(availW - tok::space_4 + ImGui::GetStyle().WindowPadding.x);
      {
         const float sz = tok::sample_studio_sz;
         if (UiInteract::Hit("##closestudiosettings", ImVec2(sz, sz)))
            s.settingsOpen = false;
         const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
         glyph::DrawX(ImGui::GetWindowDrawList(), ImVec2((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f), sz * 0.65f,
                      ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled));
      }
      if (!s.sel.empty())
      {
         if (ActionButton::Draw(L("Whole sample##studioDeselect"), ImVec2(availW, 0.0f)))
            s.sel.clear();
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Edit the whole sample instead of the selected slices"));
      }
      if (s.sel.empty())
         DrawSampleInspector(fieldW);
      else
         DrawSliceInspector(fieldW);

      SectionCard::EndWindow();
      compact.End(); // before the child closes: the pushes were made inside it
      EndChildSafe();
   }

   // ---- the toolbar ----
   // One height (PanelKit::Chip()) for every item, one gap inside a group (space_1) and one between groups (space_3).

   using PanelKit::PushToolbarChip;
   using PanelKit::PopToolbarChip;

   constexpr float kIconW = tok::control_h;


   // An icon chip in the Timeline's toolbar grammar (the kit's chip, one glyph size per chip size).


   // A dropdown chip: the value, clipped to the chip, and the list below. The list fades and settles in
   // over one motion step and scrolls past nine rows. Returns true when the choice changed.
   bool PickerChip(const char* id, const std::vector<std::string>& items, int& cur, float w, const char* tip)
   {
      static ImGuiID sOpenId = 0;
      static double sOpenedAt = -1.0;
      const ImGuiID pid = ImGui::GetID(id);
      if (ActionButton::Draw(id, ImVec2(w, PanelKit::Chip())))
      {
         ImGui::OpenPopup(id);
         sOpenId = pid;
         sOpenedAt = ImGui::GetTime();
      }
      if (ImGui::IsItemHovered())
         HelpTip("%s", tip);
      const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImU32 tc = ImGui::GetColorU32(ImGuiCol_Text);
      const float cy = (bmin.y + bmax.y) * 0.5f;
      const std::string value = app::TruncateWithEllipsis(items[(size_t)std::clamp(cur, 0, (int)items.size() - 1)], w - 2.0f * tok::space_3);  // ui-audit-ok: bytes (byte / buffer arithmetic, not a screen quantity)
      Surface::Text(dl, ImVec2(bmin.x + tok::space_3, cy - ImGui::GetFontSize() * 0.5f), tc, value.c_str());

      const float k = sOpenId == pid ? std::clamp((float)((ImGui::GetTime() - sOpenedAt) * 1000.0 / tok::motion_on), 0.0f, 1.0f) : 1.0f;
      const float e = 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k);
      const float rowH = ImGui::GetFrameHeight();
      ImGui::SetNextWindowPos(ImVec2(bmin.x, bmax.y + tok::space_1 + (1.0f - e) * tok::space_2));
      ImGui::SetNextWindowSizeConstraints(ImVec2(std::max(tok::sample_studio_picker_chip_min, w), 0.0f), ImVec2(tok::sample_studio_window_w, rowH * tok::sample_studio_picker_chip_ratio + tok::space_3 * tok::sample_studio_window_h));
      const float savedAlpha = ImGui::GetStyle().Alpha;
      ImGui::GetStyle().Alpha = savedAlpha * e;
      bool changed = false;
      if (MenuParts::BeginPopup(id))
      {
         for (int i = 0; i < (int)items.size(); i++)
            if (MenuParts::Choice(items[(size_t)i].c_str(), i == cur) && i != cur)
            {
               cur = i;
               changed = true;
            }
         MenuParts::EndPopup();
      }
      ImGui::GetStyle().Alpha = savedAlpha;
      return changed;
   }

   void DrawSliceMenu()
   {
      Studio& s = S();
      if (!MenuParts::BeginPopup("##studioSliceMenu"))
         return;
      if (MenuParts::SubMenu(T("By transients"), !s.onsetJob))
      {
         const struct { const char* label; float sens; } kinds[] = { { "Fewer", 40.0f }, { "Normal", 65.0f }, { "More", 85.0f } };
         for (const auto& k : kinds)
            if (MenuParts::Item(T(k.label)))
               SliceByTransients(k.sens);
         MenuParts::Separator();
         for (int m : { 8, 16, 32, 64 })
         {
            char lab[32];
            snprintf(lab, sizeof(lab), "%s %d", T("At most"), m);
            if (MenuParts::Choice(lab, s.onsetMax == m))
               s.onsetMax = m;
         }
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("By grid")))
      {
         const double fpb = FramesPerBeat();
         if (MenuParts::Item(T("1 bar")))
            SliceByGrid(fpb * 4.0);
         if (MenuParts::Item(T("1/4")))
            SliceByGrid(fpb);
         if (MenuParts::Item(T("1/8")))
            SliceByGrid(fpb / 2.0);
         if (MenuParts::Item(T("1/16")))
            SliceByGrid(fpb / 4.0);
         MenuParts::EndMenu();
      }
      if (MenuParts::SubMenu(T("Equal")))
      {
         for (int n : { 2, 4, 8, 16, 32 })
            if (MenuParts::Item(std::to_string(n).c_str()))
               SliceEqual(n);
         MenuParts::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Clear slices"), nullptr, false, s.doc.Count() > 1))
         ClearSlices();
      MenuParts::EndPopup();
   }

   void DrawToolbar(float w)
   {
      Studio& s = S();
      const bool has = s.src != nullptr;
      const float x0 = ImGui::GetCursorScreenPos().x;
      const float in = tok::space_1, between = tok::space_3;
      // The pickers give up width first, then the input picker goes (Settings still has it): the bar never scrolls.
      const float roomy = std::clamp((w - tok::sample_studio_toolbar_span) / tok::sample_studio_toolbar_ratio, 0.0f, 1.0f);
      const bool showInput = w >= tok::sample_studio_show_input_limit;

      // Make: open a file, generate (again), instrument, snap to scale, bars.
      if (PanelKit::ToolChip("##studioOpen", IconsInfinite::Folder, false, T("Open an audio file (or drop one on the Studio)")))
      {
         const std::string p = Platform::OpenAudioDialog();
         if (!p.empty())
            LoadFile(p);
      }
      FormParts::Inline(0.0f, between);
      // The transport: play, back, record and its input, in the Timeline's and the Piano Roll's place.
      const bool playing = Transport::Instance().IsPlaying() && gAudioMode == AudioMode::Studio;
      Ui::BeginDisabled(!has);
      if (PanelKit::ToolChip("##studioPlay", playing ? IconsInfinite::PauseFill : IconsInfinite::PlayFill, playing,
                   playing ? T("Stop") : T("Play the edit (pauses the canvas audio)"), true))
         TogglePlay();
      FormParts::Inline(0.0f, in);
      // Greyed with Play: with nothing loaded there is no start to return to.
      if (PanelKit::ToolChip("##studioRewind", IconsInfinite::Rewind, false, T("Return to Start")))
      {
         s.headFrame = -1.0;
         if (playing)
            AudioEngine::Instance().StudioLoop().Restart();
      }
      Ui::EndDisabled();
      FormParts::Inline(0.0f, in);
      {
         const bool haveIn = HasAudioInput();
         if (!haveIn && !s.recording)
            Ui::BeginDisabled();
         if (PanelKit::ToolChip("##studioRecord", s.recording ? IconsInfinite::RecordFill : IconsInfinite::Record, s.recording,
                      s.recording ? T("Stop recording (R)") : haveIn ? T("Record the audio input into a new sample (R)") : T("Connect an audio input to record")))
            s.recording ? StopRecording(true) : StartRecording();
         if (!haveIn && !s.recording)
            Ui::EndDisabled();
         // Which input Record takes, shared with Settings and the Audio In node.
         if (haveIn && showInput && !Platform::PluginModeActive())
         {
            const std::vector<Platform::AudioDeviceInfo>& inputs = AudioInputs();
            std::vector<std::string> names { T("System default") };
            int cur = 0;
            for (const Platform::AudioDeviceInfo& d : inputs)
            {
               names.push_back(d.name);
               if (d.deviceId == gAudioInputDeviceId)
                  cur = (int)names.size() - 1;
            }
            FormParts::Inline(0.0f, in);
            Ui::BeginDisabled(s.recording);
            if (PickerChip("##studioInput", names, cur, 72.0f + 60.0f * roomy, T("Audio input to record from")))
            {
               gAudioInputDeviceId = cur > 0 ? inputs[(size_t)cur - 1].deviceId : 0;
               Platform::AudioInputCaptureSetDevice(gAudioInputDeviceId);
            }
            Ui::EndDisabled();
         }
      }
      FormParts::Inline(0.0f, between);
      {
         static const PillGroup::Segment kUnits[3] = { { "studio.unit.bars", "Bars" }, { "studio.unit.time", "Time" }, { "studio.unit.samples", "Samples" } };
         const int picked = TimeRuler::UnitPills("studiounit", kUnits, 3, s.ruler);
         if (picked >= 0)
            s.ruler = picked;
      }
      FormParts::Inline(0.0f, between);
      Ui::BeginDisabled(!has);
      {
         // The tool dropdown, the same as the Timeline's and the Piano Roll's.
         const bool nonDefault = s.tool != 0;
         ActionButton::Scoped() = nonDefault ? ActionButton::Kind::Selected : ActionButton::Kind::Plain;
         const bool clicked = ActionButton::Draw("##studioToolPicker", ImVec2(PanelKit::Chip(), PanelKit::Chip()));
         ActionButton::Scoped() = ActionButton::Kind::Plain;
         if (ImGui::IsItemHovered())
            HelpTip("%s", T("Tool: Select (A), Cut (B), Hand (H) - click to choose a tool. Double-click above the wave cuts with any tool"));
         const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
         const ImU32 col = nonDefault ? tok::Role(tok::col::ink_white) : ImGui::GetColorU32(ImGuiCol_Text);
         const char* tg = s.tool == 1 ? IconsInfinite::Scissors : s.tool == 2 ? IconsInfinite::Hand : IconsInfinite::Pointer;
         ImDrawList* tdl = ImGui::GetWindowDrawList();
         glyph::Draw(tdl, ImVec2((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f), tok::icon_control, col, tg);
         if (clicked)
            ImGui::OpenPopup("##studioToolMenu");
         ImGui::SetNextWindowPos(ImVec2(bmin.x, bmax.y + tok::space_1));
         if (MenuParts::BeginPopup("##studioToolMenu"))
         {
            if (MenuParts::Item(L("Select"), "A", s.tool == 0))
               s.tool = 0;
            if (MenuParts::Item(L("Blade"), "B", s.tool == 1))
               s.tool = 1;
            if (MenuParts::Item(L("Hand"), "H", s.tool == 2))
               s.tool = 2;
            MenuParts::Separator();
            const double mid = s.viewStart + s.viewLen * 0.5;
            if (MenuParts::Item(L("Zoom In"), "="))
               ZoomAround(mid, 0.8);
            if (MenuParts::Item(L("Zoom Out"), "-"))
               ZoomAround(mid, 1.25);
            if (MenuParts::Item(L("Fit"), "F"))
               ViewAll();
            MenuParts::EndPopup();
         }
      }
      FormParts::Inline(0.0f, in);
      if (PanelKit::ToolChip("##studioSnap", IconsInfinite::Snap, s.snapGrid, s.snapGrid ? T("Markers snap to 16ths (Shift while dragging: free)") : T("Snap markers to 16ths")))
         s.snapGrid = !s.snapGrid;
      FormParts::Inline(0.0f, between);
      if (PanelKit::ToolTextChip(L("Slice##studioSlice")))
         ImGui::OpenPopup("##studioSliceMenu");
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         HelpTip("%s", T("Cut the sample by transients, grid or into equal parts"));
      Ui::EndDisabled();
      const auto toggle = [&](const char* id, const char* glyphStr, bool& v, const char* tip)
      {
         FormParts::Inline(0.0f, in);
         if (PanelKit::ToolChip(id, glyphStr, v, tip))
         {
            PushUndo();
            v = !v;
            s.dirty = true;
            AudioEngine::Instance().StudioLoop().SetLoop(s.doc.wide.loop);
            AudioEngine::Instance().StudioLoop().Restart();
         }
      };
      toggle("##studioLoop", IconsInfinite::Loop, s.doc.wide.loop, T("Loop: on repeats the edit, off plays it once"));
      toggle("##studioPP", IconsInfinite::PingPong, s.doc.wide.pingPong, T("Ping-pong: while looping, play forward then back"));
      toggle("##studioRev", IconsInfinite::Reverse, s.doc.wide.reverse, T("Reverse: play the whole edit backwards"));

      FormParts::Inline(0.0f, between);
      if (PanelKit::ToolTextChip(L("Generate##studioGen"), false, s.busy ? ActionButton::Kind::Go : ActionButton::Kind::Primary))
      {
         if (s.busy)
            s.gen->Cancel();
         Render(false);
      }
      if (ImGui::IsItemHovered())
         HelpTip("%s", s.busy ? T("Making a take: click to start over") : T("Generate a new take"));
      FormParts::Inline(0.0f, in);
      {
         static std::vector<std::string> parts;
         if (parts.empty())
            for (P p : kParts)
               parts.push_back(SampleStyles::PartName(p));
         // Only Generate makes a take: the pickers set what the next one will be.
         PickerChip("##studioPart", parts, s.part, 72.0f + 40.0f * roomy, T("Instrument (for the next Generate)"));
      }
      FormParts::Inline(0.0f, in);
      if (PanelKit::ToolChip("##studioScale", s.followScale ? IconsInfinite::NoteSnapFill : IconsInfinite::NoteSnap, s.followScale,
                   s.followScale ? T("The next Generate snaps to the project's key and scale") : T("Snap the next Generate to the project's key and scale")))
         s.followScale = !s.followScale;
      FormParts::Inline(0.0f, in);
      {
         static std::vector<std::string> bars;
         if (bars.empty())
            for (const char* b : { "1 bar", "2 bars", "4 bars", "8 bars" })
               bars.push_back(T(b));
         PickerChip("##studioBars", bars, s.barsIdx, 66.0f, T("Length (for the next Generate)"));
      }


      DrawSliceMenu();
      DrawReplaceConfirm();

      // Out, pinned right: export, convert to patch, convert to node, Sample Audio.
      const char* exportL = L("Export##studioExport");
      const char* convertL = L("Convert##studioConvert");
      // Sample Audio: the twin of Session's and the Timeline's chip.
      const bool studioMode = gAudioMode == AudioMode::Studio;
      const char* audioL = T("Audio");
      const float audioW = ImGui::CalcTextSize(audioL).x + tok::sample_studio_audio_w_ratio * tok::space_2;
      const float rightW = PanelKit::ToolTextW(exportL) + PanelKit::ToolTextW(convertL) + audioW + kIconW + tok::sample_studio_right_w_ratio * in;
      FormParts::Inline(0.0f, 0.0f);
      ImGui::SetCursorScreenPos(ImVec2(std::max(ImGui::GetCursorScreenPos().x + between, x0 + w - rightW), ImGui::GetCursorScreenPos().y));
      Ui::BeginDisabled(!has || s.busy);
      if (PanelKit::ToolTextChip(exportL))
         ImGui::OpenPopup("##studioExportMenu");
      FormParts::Inline(0.0f, in);
      if (PanelKit::ToolTextChip(convertL))
         ImGui::OpenPopup("##studioNodeMenu");
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         HelpTip("%s", T("Put the edit on the canvas: the patch that made it, or a node that plays it"));
      Ui::EndDisabled();
      FormParts::Inline(0.0f, in);
      if (ChipButton::Draw(audioL, studioMode, PanelKit::Chip()))
         SetStudioAudio(!studioMode);
      if (ImGui::IsItemHovered())
         HelpTip("%s", !gAudioStartError.empty() && AudioEngine::Instance().SampleRate() <= 0.0
                          ? gAudioStartError.c_str()
                          : T("Sample Audio: you hear the Studio's edit; the canvas, Session and Timeline stay silent"));
      FormParts::Inline(0.0f, in);
      if (PanelKit::ToolChip("##studioSettings", IconsInfinite::Edit, s.settingsOpen, T("Sample and slice settings")))
         s.settingsOpen = !s.settingsOpen;

      if (MenuParts::BeginPopup("##studioExportMenu"))
      {
         if (MenuParts::Item(T("WAV, 24-bit")))
            Export("wav", AudioFileWriter::Format::Wav, 24);
         if (MenuParts::Item(T("WAV, 16-bit")))
            Export("wav", AudioFileWriter::Format::Wav, 16);
         if (MenuParts::Item(T("FLAC")))
            Export("flac", AudioFileWriter::Format::Flac, 24);
         if (MenuParts::Item(T("MP3")))
            Export("mp3", AudioFileWriter::Format::Mp3, 16);
         MenuParts::Separator();
         if (MenuParts::Item(T("WAV, choose where...")))
         {
            const std::string path = Platform::SaveWavDialog(SourceName() + ".wav");
            if (!path.empty())
               WriteEdit(path, "wav", AudioFileWriter::Format::Wav, 24);
         }
         if (MenuParts::Item(T("Each slice to a folder..."), nullptr, false, s.doc.Count() > 1))
            ExportSlices();
         MenuParts::EndPopup();
      }
      if (MenuParts::BeginPopup("##studioNodeMenu"))
      {
         if (MenuParts::Item(T("Patch"), nullptr, false, s.take.has_value()))
            ConvertToPatch();
         if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            HelpTip("%s", s.take ? T("The graph that made the take, as a group on the canvas") : T("Only for a generated take"));
         MenuParts::Separator();
         static const char* const types[] = { "Generate Samples", "Sampler", "Slicer", "Molder", "Grain Molder", "PaulStretch", "Granular" };
         for (const char* t : types)
         {
            const bool gen = t == types[0];
            if (MenuParts::Item(T(t), nullptr, false, !gen || s.take.has_value()))
               ConvertToNode(t);
            if (gen)
               MenuParts::Separator();
         }
         MenuParts::EndPopup();
      }
   }

   // A file dropped anywhere on the Studio opens in it (the canvas leaves drops inside this rect alone).
   void TakeDrops()
   {
      // A sample dragged from the Library (StagePopupsA hands it over on release).
      if (!gSampleStudioPendingDrop.empty())
      {
         const std::string path = std::move(gSampleStudioPendingDrop);
         gSampleStudioPendingDrop.clear();
         if (S().recording)
            S().status = T("Stop recording first");
         else
            LoadFile(path);
      }
      if (gDroppedFiles.empty() || gDropPos.x < gSampleStudioRectMin.x || gDropPos.x >= gSampleStudioRectMax.x ||
          gDropPos.y < gSampleStudioRectMin.y || gDropPos.y >= gSampleStudioRectMax.y)
         return;
      for (const std::string& p : gDroppedFiles)
         if (IsAudioPath(p))
         {
            if (S().recording)
               S().status = T("Stop recording first");
            else
               LoadFile(p);
            break;
         }
      gDroppedFiles.clear();
   }

   void DrawStudio()
   {
      Studio& s = S();
      // Review shots (INFINITE_OPENPANELS=studiodemo): a take is made on open so the panel has something to show.
      static bool sDemo = [] { const char* op = getenv("INFINITE_OPENPANELS"); return op != nullptr && std::strstr(op, "studiodemo") != nullptr; }();
      if (sDemo)
      {
         sDemo = false;
         s.settingsOpen = std::strstr(getenv("INFINITE_OPENPANELS"), "studiosettings") != nullptr;
         Render(false);
      }
      PollEngine();
      // INFINITE_OPENPANELS=...,studioslices: cut the first take into 8 and dress two slices, to review the editor.
      static bool sDemoSlices = [] { const char* op = getenv("INFINITE_OPENPANELS"); return op != nullptr && std::strstr(op, "studioslices") != nullptr; }();
      if (sDemoSlices && s.src && !s.busy)
      {
         sDemoSlices = false;
         s.doc.FromEqual(8, s.doc.StartFrame(), s.doc.endFrame);
         s.doc.slices[2].p.reverse = true;
         s.doc.slices[2].colour = tok::sample_studio_colour;
         s.doc.slices[5].p.mute = true;
         SelectOnly(3);
         s.dirty = true;
      }
      // INFINITE_OPENPANELS=...,studioend: pull the end marker in to 60% and show the whole take, to review the wave
      // past the end marker (it used to draw as a solid block there).
      static bool sDemoEnd = [] { const char* op = getenv("INFINITE_OPENPANELS"); return op != nullptr && std::strstr(op, "studioend") != nullptr; }();
      if (sDemoEnd && s.src && !s.busy && !sDemoSlices)
      {
         sDemoEnd = false;
         const int64_t a = s.doc.slices.back().start + 1;
         s.doc.endFrame = std::max(a, s.doc.StartFrame() + (int64_t)((double)(Frames() - s.doc.StartFrame()) * 0.6));
         ViewAll();
         s.dirty = true;
      }
      // INFINITE_OPENPANELS=...,studiopatch: convert the first take to a patch, to review the layout.
      static bool sDemoPatch = [] { const char* op = getenv("INFINITE_OPENPANELS"); return op != nullptr && std::strstr(op, "studiopatch") != nullptr; }();
      if (sDemoPatch && s.take)
      {
         sDemoPatch = false;
         ConvertToPatch();
      }
      TakeDrops();
      PollOnsets();
      PollRecording();
      PumpRender();
      StudioLoopPlayer& player = AudioEngine::Instance().StudioLoop();
      player.SetGain(gAudioMode == AudioMode::Studio && !s.recording ? 0.8f : 0.0f);
      // Loop off: the edit played once, so the transport stops (as a one-shot does in the Sampler).
      if (!s.doc.wide.loop && player.Finished() && gAudioMode == AudioMode::Studio && Transport::Instance().IsPlaying())
      {
         player.Restart();
         LaunchRequestTogglePlay();
      }

      const float w = std::max(1.0f, Ui::AvailW());
      DrawToolbar(w);
      // Right-click the toolbar's empty space: dock top or bottom.
      const ImVec2 tbMin(ImGui::GetWindowPos().x, ImGui::GetItemRectMin().y), tbMax(tbMin.x + ImGui::GetWindowSize().x, ImGui::GetItemRectMax().y);
      if (MenuParts::RightPressed() && ImGui::IsMouseHoveringRect(tbMin, tbMax) && !ImGui::IsAnyItemHovered() &&
          ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
         ImGui::OpenPopup("##studioDockMenu");
      if (MenuParts::TestOpen("##studioDockMenu"))
         ImGui::OpenPopup("##studioDockMenu");
      if (MenuParts::BeginPopup("##studioDockMenu"))
      {
         if (MenuParts::SubMenu(L("Dock Position")))
         {
            const bool top = gSampleStudioDock == 3;
            if (MenuParts::Item(L("Sample Studio at Bottom"), nullptr, !top) && top)
               gSampleStudioDock = 0;
            if (MenuParts::Item(L("Sample Studio at Top"), nullptr, top) && !top)
               gSampleStudioDock = 3;
            MenuParts::EndMenu();
         }
         MenuParts::Separator();
         if (MenuParts::Item(L("Close Sample Studio")))
         {
            StopRecording(false);
            gSampleStudioOpen = false;
         }
         MenuParts::EndPopup();
      }
      if (!s.status.empty())
      {
         ImGui::TextDisabled("%s", s.status.c_str());
         if (ImGui::IsItemClicked())
            s.status.clear();
      }

      Ui::Spacer(Ui::Space::S1);
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const ImVec2 avail = Ui::Avail();
      const float h = std::max(tok::sample_studio_min, avail.y);
      const float gap = ImGui::GetStyle().ItemSpacing.x;
      const float panelW = kSettingsW;
      const float settingsW = s.settingsOpen ? panelW + gap : 0.0f;
      DrawWave(origin, ImVec2(std::max(tok::sample_studio_min, avail.x - settingsW), h));
      if (s.settingsOpen)
      {
         ImGui::SetCursorScreenPos(ImVec2(origin.x + avail.x - panelW, origin.y));
         DrawSettings(panelW);
      }
   }

   // ---- save and load ----

   std::string Esc(const std::string& v)
   {
      std::string o;
      for (char c : v)
      {
         if (c == ' ' || c == '%' || c == '=' || c == '\n' || c == '\r' || c == '\t')
         {
            char b[16];
            snprintf(b, sizeof(b), "%%%s", UiFmt::HexU2((unsigned char)c).c);
            o += b;
         }
         else
            o += c;
      }
      return o;
   }

   std::string Unesc(const std::string& v)
   {
      std::string o;
      for (size_t i = 0; i < v.size(); i++)
      {
         if (v[i] == '%' && i + tok::sample_studio_unesc_gap < v.size())
         {
            o += (char)strtol(v.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
         }
         else
            o += v[i];
      }
      return o;
   }
}

// `studio 1`, then `src path=<file>` or `gen <recipe>`, then the SliceSet's own lines. Empty when nothing is open.
std::string SampleStudioSerialize()
{
   const Studio& s = S();
   if (!s.src || (s.path.empty() && !s.take))
      return std::string();
   std::string out = "studio 1\n";
   if (s.take)
   {
      const SampleStyles::Recipe& r = s.take->recipe;
      char b[512];
      snprintf(b, sizeof(b),
               "gen style=%s seed=%u var=%s bars=%d bpm=%s key=%d scale=%d part=%d personal=%d tone=%s energy=%s space=%s mood=%s card=%d follow=%d\n",
               Esc(r.style).c_str(), (unsigned)r.seed, UiFmt::G9((double)r.variation).c, r.bars, UiFmt::G9((double)r.bpm).c, r.key, r.scale, (int)r.part,
               r.personal ? 1 : 0, UiFmt::G9((double)r.tone).c, UiFmt::G9((double)r.energy).c, UiFmt::G9((double)r.space).c, UiFmt::G9((double)r.mood).c, s.take->card, s.followScale ? 1 : 0);
      out += b;
   }
   else
      out += "src path=" + Esc(s.path) + "\n";
   out += s.doc.Serialize();
   return out;
}

void SampleStudioApply(const std::string& text)
{
   Studio& s = S();
   if (s.job)
      s.job->cancel.store(true);
   if (s.onsetJob)
      s.onsetJob->abort.store(true);
   s.onsetJob.reset();
   s.undo.clear();
   s.redo.clear();
   s.sel.clear();
   s.pendingDoc.reset();
   s.status.clear();
   if (text.empty())
   {
      s.src.reset();
      s.path.clear();
      s.take.reset();
      s.doc = SliceSet();
      s.heard.reset();
      s.dirty = true;
      return;
   }
   std::istringstream in(text);
   std::string line, rest;
   std::getline(in, line);
   if (line.rfind("studio ", 0) != 0)
      return;
   std::string source;
   std::getline(in, source);
   for (std::string l; std::getline(in, l);)
      rest += l + "\n";
   SliceSet doc;
   if (!SliceSet::Parse(rest, doc))
      return;
   std::map<std::string, std::string> kv;
   std::istringstream src(source);
   std::string tag, tok;
   src >> tag;
   while (src >> tok)
      if (const size_t eq = tok.find('='); eq != std::string::npos)
         kv[tok.substr(0, eq)] = Unesc(tok.substr(eq + 1));
   const auto num = [&](const char* k, double d) { const auto it = kv.find(k); return it == kv.end() ? d : atof(it->second.c_str()); };
   if (tag == "src")
   {
      const std::string path = kv["path"];
      if (!LoadFile(path))
         return;
      s.undo.clear();
      s.doc = doc;
      s.doc.endFrame = std::min(s.doc.endFrame, Frames());
      ViewAll();
      s.dirty = true;
   }
   else if (tag == "gen")
   {
      TakeInfo t;
      t.recipe.style = kv.count("style") ? kv["style"] : t.recipe.style;
      t.recipe.seed = (uint32_t)num("seed", 1);
      t.recipe.variation = (float)num("var", 0.5);
      t.recipe.bars = (int)num("bars", 2);
      t.recipe.bpm = (float)num("bpm", 0);
      t.recipe.key = (int)num("key", -1);
      t.recipe.scale = (int)num("scale", -1);
      t.recipe.part = (SampleStyles::Part)(int)num("part", 0);
      t.recipe.personal = num("personal", 0) != 0.0;
      t.recipe.tone = (float)num("tone", 0);
      t.recipe.energy = (float)num("energy", 0);
      t.recipe.space = (float)num("space", 0);
      t.recipe.mood = (float)num("mood", 0);
      t.card = (int)num("card", 0);
      s.followScale = num("follow", 0) != 0.0;
      // The take is made again from its recipe; the edit goes on once it lands (PollEngine).
      s.src.reset();
      s.heard.reset();
      s.take = t;
      s.pendingDoc = doc;
      if (s.busy)
         s.gen->Cancel();
      Render(true);
   }
}

// ---- the agent's hands on the Studio (`infinite studio generate|status|export|node`) ----

std::vector<std::string> SampleStudioParts()
{
   std::vector<std::string> out;
   for (P p : kParts)
      out.push_back(SampleStyles::PartName(p));
   return out;
}

bool SampleStudioGenerate(const std::string& part, int bars, std::string& err)
{
   Studio& s = S();
   int at = -1;
   for (int i = 0; i < (int)(sizeof(kParts) / sizeof(kParts[0])); i++)
      if (part == SampleStyles::PartName(kParts[i]) || part + "s" == SampleStyles::PartName(kParts[i]))
         at = i;
   if (at < 0)
   {
      err = "no part '" + part + "'";
      return false;
   }
   if (s.recording)
   {
      err = "the Sample studio is recording";
      return false;
   }
   s.part = at;
   for (int i = 0; i < 4; i++)
      if (kBars[i] == bars)
         s.barsIdx = i;
   gSampleStudioOpen = true;
   if (s.busy)
      s.gen->Cancel();
   s.dropTake = false;
   Render(false);
   return true;
}

// {busy, ready, name, seconds}: whether a take is being made and what the Studio holds.
void SampleStudioStatus(bool& busy, bool& ready, std::string& name, double& seconds)
{
   const Studio& s = S();
   busy = s.busy;
   ready = s.src != nullptr && !s.busy;
   name = s.src ? SourceName() : std::string();
   seconds = s.src ? (double)Frames() / Sr() : 0.0;
}

// MENUALIVETEST: the Studio's own clipboard and the auditions so far, so Copy and Play slice read as alive.
std::string SampleStudioTestFingerprint()
{
   const Studio& s = S();
   return "studio clip " + std::to_string(s.clip.has_value()) + " auditions " + std::to_string(s.auditions);
}

// PANELCONTROLTEST: how many steps the Studio's own undo holds.
size_t SampleStudioTestUndoDepth()
{
   return S().undo.size();
}

// PANELCONTROLTEST: a take cut into eight with one slice selected; false while the take is still being made.
bool SampleStudioTestSlicedTake()
{
   Studio& s = S();
   if (s.busy)
      return false;
   if (!s.src)
   {
      Render(false);
      return false;
   }
   s.doc.FromEqual(8, s.doc.StartFrame(), s.doc.endFrame);
   SelectOnly(3);
   s.dirty = true;
   return true;
}

void SampleStudioTestReset()
{
   S().clip.reset();
}

// The edit as heard, as a 24-bit wav at `path` (empty: the Recordings folder). "" when nothing is there.
std::string SampleStudioExportWav(const std::string& path)
{
   return WriteEdit(path, "wav", AudioFileWriter::Format::Wav, 24);
}

// The Studio's Make node menu: Generate Samples, Sampler, Slicer, Molder, Grain Molder, PaulStretch or Granular.
int SampleStudioToNode(const std::string& type, std::string& err)
{
   static const char* const types[] = { "Generate Samples", "Sampler", "Slicer", "Molder", "Grain Molder", "PaulStretch", "Granular" };
   for (const char* t : types)
      if (type == t)
      {
         if (!S().src || S().busy)
         {
            err = S().busy ? "the take is still being made" : "the Sample studio is empty";
            return -1;
         }
         GraphNode* gn = ConvertToNode(t);
         if (gn == nullptr)
            err = "could not make the node";
         return gn != nullptr ? gn->index : -1;
      }
   err = "node type is one of: Generate Samples, Sampler, Slicer, Molder, Grain Molder, PaulStretch, Granular";
   return -1;
}

// `studio <verb>`: the Studio's toolbar, wave menu and keys. Times are seconds of the source, slices count from 0.
bool SampleStudioRun(const std::string& what, const std::string& arg, const nlohmann::json& fields, nlohmann::json& out, std::string& err)
{
   Studio& s = S();
   gSampleStudioOpen = true;
   const auto state = [&]() {
      nlohmann::json slices = nlohmann::json::array();
      const double sr = Sr();
      for (int i = 0; i < s.doc.Count(); i++)
         slices.push_back({ { "start", (double)s.doc.slices[(size_t)i].start / sr }, { "end", (double)s.doc.EndOf(i) / sr } });
      out = { { "slices", slices }, { "selected", SelectedIndices() }, { "tool", s.tool == 1 ? "blade" : s.tool == 2 ? "hand" : "select" },
              { "view", { s.viewStart / sr, s.viewLen / sr } }, { "seconds", (double)Frames() / sr }, { "recording", s.recording } };
   };
   if (what == "slices")
   {
      state();
      return true;
   }
   if (what == "tool")
   {
      if (arg != "select" && arg != "blade" && arg != "hand")
      {
         err = "studio tool select|blade|hand";
         return false;
      }
      s.tool = arg == "blade" ? 1 : arg == "hand" ? 2 : 0;
      state();
      return true;
   }
   if (what == "settings")
   {
      s.settingsOpen = arg != "off";
      return true;
   }
   if (what == "record")
   {
      if (arg == "stop")
         StopRecording(true);
      else if (!HasAudioInput())
      {
         err = "there is no audio input to record from";
         return false;
      }
      else
         StartRecording();
      state();
      return true;
   }
   if (!s.src || s.busy)
   {
      err = s.busy ? "the take is still being made" : "the Sample studio is empty: studio generate first";
      return false;
   }
   const auto frameOf = [&](const char* key) { return (int64_t)std::llround(fields.value(key, 0.0) * Sr()); };
   if (what == "zoom")
   {
      const double mid = s.viewStart + s.viewLen * 0.5;
      if (arg == "in")
         ZoomAround(mid, 0.8);
      else if (arg == "out")
         ZoomAround(mid, 1.25);
      else if (arg == "fit")
         ViewAll();
      else if (arg == "selection" && !SelectedIndices().empty())
         ZoomToSelection();
      else
      {
         err = "studio zoom in|out|fit|selection (selection needs a selected slice)";
         return false;
      }
   }
   else if (what == "select")
   {
      if (arg == "next" || arg == "prev")
         SelectStep(arg == "next" ? 1 : -1);
      else
      {
         s.sel.clear();
         for (const nlohmann::json& i : fields.value("slices", nlohmann::json::array()))
            if (i.get<int>() >= 0 && i.get<int>() < s.doc.Count())
               s.sel.push_back(s.doc.slices[(size_t)i.get<int>()].id);
         if (s.sel.empty())
         {
            err = "studio select next|prev, or slices=[0,1]";
            return false;
         }
         s.primary = s.sel.front();
      }
   }
   else if (what == "split")
      Split(frameOf("at"));
   else if (what == "slice")
   {
      // by hand-placed slices: the command is the confirmation the dialog asks for.
      s.replaceConfirmed = true;
      if (arg == "transients")
         SliceByTransients(fields.value("sensitivity", 65.0f));
      else if (arg == "grid")
         SliceByGrid(FramesPerBeat() * fields.value("beats", 1.0));
      else if (arg == "equal")
         SliceEqual(std::clamp(fields.value("count", 8), 2, SliceSet::kMaxSlices));
      else
      {
         s.replaceConfirmed = false;
         err = "studio slice transients|grid|equal (sensitivity=40..85, beats=0.25, count=8)";
         return false;
      }
      s.replaceConfirmed = false;
   }
   else if (what == "normalise")
   {
      if (!s.heard)
      {
         err = "the edit has not been rendered yet; try again";
         return false;
      }
      Normalise();
   }
   else if (what == "clear")
      ClearSlices();
   else if (what == "paste")
   {
      if (!s.clip)
      {
         err = "nothing copied: studio copy first";
         return false;
      }
      if (fields.contains("at"))
         InsertClip(*s.clip, frameOf("at"));
      else
         Paste();
   }
   else if (what == "join" || what == "delete" || what == "copy" || what == "duplicate" || what == "play" || what == "samplers")
   {
      if (SelectedIndices().empty())
      {
         err = "select a slice first: studio select slices=[0]";
         return false;
      }
      if (what == "join")
         JoinSelected();
      else if (what == "delete")
         DeleteSelected();
      else if (what == "copy")
         CopySelected();
      else if (what == "duplicate")
         DuplicateSelected();
      else if (what == "samplers")
         SelectedToSamplers();
      else
      {
         SetStudioAudio(true);
         Audition(s.doc.IndexOfId(s.primary));
      }
   }
   else if (what == "save")
   {
      // The Export menu: wav (24-bit), wav16, flac, mp3; or slices, one file per slice into a folder.
      const std::string path = fields.value("path", std::string());
      if (arg == "slices")
      {
         const std::vector<std::string> paths = WriteSlices(path);
         if (paths.empty())
         {
            err = "no slice could be written";
            return false;
         }
         NoteKept("slices");
         out = { { "paths", paths } };
         return true;
      }
      const bool wav16 = arg == "wav16", flac = arg == "flac", mp3 = arg == "mp3";
      if (!wav16 && !flac && !mp3 && arg != "wav")
      {
         err = "studio save wav|wav16|flac|mp3|slices [path=]";
         return false;
      }
      const std::string made = WriteEdit(path, flac ? "flac" : mp3 ? "mp3" : "wav",
                                         flac ? AudioFileWriter::Format::Flac : mp3 ? AudioFileWriter::Format::Mp3 : AudioFileWriter::Format::Wav,
                                         wav16 || mp3 ? 16 : 24);
      if (made.empty())
      {
         err = "could not write the file";
         return false;
      }
      out = { { "path", made } };
      return true;
   }
   else
   {
      err = "studio set|generate|status|export|node|slices|tool|zoom|select|split|slice|join|clear|normalise|copy|paste|delete|duplicate|play|samplers|save|record|settings";
      return false;
   }
   state();
   return true;
}

static bool sStudioDrawn = false;

// Every frame the Studio is closed: however it was closed (rail, key, menu, patch load), its sound goes with it.
void SampleStudioWhenClosed()
{
   if (!sStudioDrawn && gAudioMode != AudioMode::Studio)
      return;
   sStudioDrawn = false;
   if (gAudioMode == AudioMode::Studio)
      SetStudioAudio(false);
   SilenceStudio();
}

void DrawSampleStudioDocked(const char* id, const ImVec2& size)
{
   sStudioDrawn = true;
   const float kGrip = PanelFrame::kGap;
   const bool gripFirst = gSampleStudioDock != 3; // bottom: the grip sits on top
   ImGui::BeginChild(id, size, false);
   gSampleStudioRectMin = ImGui::GetWindowPos();
   gSampleStudioRectMax = ImVec2(gSampleStudioRectMin.x + ImGui::GetWindowSize().x, gSampleStudioRectMin.y + ImGui::GetWindowSize().y);
   gSampleStudioClaimedKeys = false;
   const ImVec2 inner = Ui::Avail();
   auto grip = [&]()
   {
      UiInteract::Hit("##studiogrip", ImVec2(std::max(1.0f, inner.x), kGrip));
      DrawPanelSeam(false, gripFirst);
      if (ImGui::IsItemHovered() || ImGui::IsItemActive())
         ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsItemActive())
      {
         gSampleStudioHeight += gripFirst ? -ImGui::GetIO().MouseDelta.y : ImGui::GetIO().MouseDelta.y;
         gSampleStudioHeight = std::max(kMinHeight, gSampleStudioHeight);
      }
   };
   if (gripFirst)
      grip();
   const ImVec2 gap = ImGui::GetStyle().ItemSpacing;
   const ImVec2 cardSize(std::max(1.0f, inner.x), std::max(1.0f, inner.y - kGrip - gap.y));
   PanelFrame::Insets in;
   if (gripFirst)
      in.t = 0.0f;
   else
      in.b = 0.0f;
   PanelFrame::BeginCard("##studiopanelcontent", cardSize, in);
   DrawStudio();
   PanelFrame::EndCard();
   if (!gripFirst)
      grip();
   const ImVec2 savedSpacing = ImGui::GetStyle().ItemSpacing;
   ImGui::GetStyle().ItemSpacing = ImVec2(0.0f, 0.0f);
   EndChildSafe();
   ImGui::GetStyle().ItemSpacing = savedSpacing;
}
}
