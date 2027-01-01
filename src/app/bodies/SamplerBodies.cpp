// Sampler, slicer, molder, granular, drum sequencer, looper and MPC bodies (moved verbatim from main.cpp).
#include "app/ui/design/components/StepCell.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/components/EmptyState.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/PinDot.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/AppShared.h"
#include "app/ui/design/DrawParam.h"
#include "platform/AppPaths.h"
#include "core/Notices.h"
#include "audio/AudioFileWriter.h"
#include "app/ui/design/components/AudioViz.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/Surface.h"

namespace app
{
   // ---- Audio Meter ------------------------------------------------------
   // A stereo bridge meter: L and R bars either side of one shared dB scale,
   // each showing RMS (solid) inside peak (translucent), a peak-hold line,
   // and a max-peak readout above that turns red once the channel has hit
   // 0 dBFS. Click anywhere on it to clear the readouts, holds and clip.
   //
   // The scale is piecewise rather than linear in dB so the working range
   // (-24..0) gets most of the pixels - a linear -60..0 scale gives -60..-40,
   // which nobody mixes at, as much height as the top 20 dB. Breakpoints are
   // our own, picked so every labelled tick stays at least one text line
   // apart at the meter's fixed height.
   namespace AudioMeterScale
   {
      struct Point { float db, frac; };
      static const Point kCurve[] = {
         { -60.0f, 0.00f }, { -48.0f, 0.10f }, { -36.0f, 0.22f }, { -24.0f, 0.38f },
         { -18.0f, 0.48f }, { -12.0f, 0.60f }, { -6.0f, 0.75f },  { -3.0f, 0.83f },
         { 0.0f, 0.92f },   { 3.0f, 1.00f },
      };

      inline float DbToFrac(float db)
      {
         const int n = (int)(sizeof(kCurve) / sizeof(kCurve[0]));
         if (db <= kCurve[0].db)
            return 0.0f;
         for (int i = 1; i < n; i++)
         {
            if (db <= kCurve[i].db)
            {
               const float t = (db - kCurve[i - 1].db) / (kCurve[i].db - kCurve[i - 1].db);
               return kCurve[i - 1].frac + t * (kCurve[i].frac - kCurve[i - 1].frac);
            }
         }
         return 1.0f;
      }

      inline float LevelToDb(float lvl) { return lvl > 1e-5f ? 20.0f * log10f(lvl) : -120.0f; }

      // "-inf" below the floor, explicit sign above 0 so an over reads as one.
      inline void FormatDb(char* buf, size_t size, float lvl)
      {
         const float db = LevelToDb(lvl);
         if (db <= -99.0f)
            snprintf(buf, size, "-inf");
         else if (db > 0.05f)
            snprintf(buf, size, "+%s", UiFmt::F1(db).c);
         else
            snprintf(buf, size, "%s", UiFmt::F1(db).c);
      }
   }


   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawAudioMeterVisualizer(AudioMeterNode* n, float x, float y, float w, float h)
   {
      using namespace AudioMeterScale;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 origin(x, y);
      const ImVec2 br(x + w, y + h);
      const bool isLight = IsThemeLight();
      // Every legend in the meter is drawn at a reduced size: at the body
      // font the scale numbers crowded the bars and each other on a 200px
      // body. The node's own caption/readout strip keep the normal size.
      ImFont* font = ImGui::GetFont();
      const float fs = tok::type_caption;
      const float textH = fs;
      auto textSize = [&](const char* t) { return font->CalcTextSizeA(fs, FLT_MAX, 0.0f, t); };
      auto text = [&](ImVec2 p, ImU32 c, const char* t) { dl->AddText(font, fs, p, c, t); };

      AudioViz::Fill(dl, origin, br);

      // Zone colours, shared by bars, hold lines and readouts: green for
      // normal level, amber for the last 6 dB of headroom, red for overs.
      const ImU32 kGreen = isLight ? tok::Base(tok::col::state_ok_deep_hi) : tok::Base(tok::col::state_ok_vivid);
      const ImU32 kAmber = isLight ? tok::Base(tok::col::state_warn) : tok::Base(tok::col::role_modulation);
      const ImU32 kRed = isLight ? tok::Base(tok::col::state_err) : tok::Base(tok::col::text_err);
      const ImU32 slotCol = isLight ? tok::Base(tok::col::ink_black, tok::sampler_audio_meter_visualizer_ink_black_alpha) : tok::Base(tok::col::ink_white, tok::sampler_audio_meter_visualizer_ink_white_alpha);
      auto zoneCol = [&](float db) { return db > 0.0f ? kRed : db > -6.0f ? kAmber : kGreen; };
      auto withAlpha = [](ImU32 c, int a) { return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT); };

      // Geometry: [readout] row on top, bars in the middle, L/R captions
      // below; bars sit either side of a centred scale column.
      const float pad = tok::space_2_5;
      const float scaleW = tok::sampler_scale_w;
      const float barW = std::min(tok::sampler_bar_w_max, (w - tok::sampler_audio_meter_visualizer_ratio * pad - scaleW) * 0.5f);
      const float groupW = tok::sampler_group_w_ratio * barW + scaleW;
      const float lx = x + (w - groupW) * 0.5f;
      const float rx = lx + barW + scaleW;
      const float scaleCx = lx + barW + scaleW * 0.5f;
      const float readTop = y + pad;
      const float readH = textH + tok::space_1_5;
      const float barTop = readTop + readH + tok::space_2_5;
      const float barBot = br.y - pad - textH - tok::space_1_5;
      const float barH = barBot - barTop;
      auto yOf = [&](float db) { return barBot - DbToFrac(db) * barH; };

      // Scale: labelled ticks as short marks in the centre column plus a
      // faint line across each bar slot; unlabelled minor marks between.
      dl->AddRectFilled(ImVec2(lx, barTop), ImVec2(lx + barW, barBot), slotCol, tok::radius_cell);
      dl->AddRectFilled(ImVec2(rx, barTop), ImVec2(rx + barW, barBot), slotCol, tok::radius_cell);
      static const float kLabelled[] = { 0.0f, -6.0f, -12.0f, -24.0f, -36.0f, -48.0f };
      static const float kMinor[] = { 3.0f, -3.0f, -9.0f, -18.0f, -30.0f, -42.0f, -54.0f };
      for (float db : kMinor)
      {
         const float ty = std::floor(yOf(db)) + 0.5f;
         AudioViz::MidLine(dl, lx + barW + tok::space_0_5, lx + barW + tok::space_1_25, ty);
         AudioViz::MidLine(dl, rx - tok::space_1_25, rx - tok::space_0_5, ty);
      }
      for (float db : kLabelled)
      {
         const float ty = std::floor(yOf(db)) + 0.5f;
         const ImU32 lineCol = db == 0.0f ? ScopeMidLineCol() : ScopeGridCol();
         dl->AddLine(ImVec2(lx, ty), ImVec2(lx + barW, ty), lineCol, tok::sampler_audio_meter_visualizer_stroke);
         dl->AddLine(ImVec2(rx, ty), ImVec2(rx + barW, ty), lineCol, tok::sampler_audio_meter_visualizer_stroke);
         char buf[8];
         snprintf(buf, sizeof(buf), "%s", UiFmt::F0(db).c);
         const ImVec2 ts = textSize(buf);
         text(ImVec2(scaleCx - ts.x * 0.5f, ty - ts.y * 0.5f), ScopeTextCol(), buf);
      }

      // One channel: peak bar (translucent), RMS bar (solid) over it, both
      // split into colour zones so the bar reads like a hardware LED stack
      // rather than one block that changes colour all at once.
      static const float kZoneEdges[] = { -120.0f, -6.0f, 0.0f, 3.0f };
      const ImU32 kZoneCols[] = { kGreen, kAmber, kRed };
      auto fillZones = [&](float bx, float levelDb, int alpha) {
         if (levelDb <= -60.0f)
            return;
         for (int z = 0; z < 3; z++)
         {
            const float lo = kZoneEdges[z];
            const float hi = std::min(kZoneEdges[z + 1], levelDb);
            if (hi <= lo)
               break;
            const float y0 = yOf(hi);
            const float y1 = z == 0 ? barBot : yOf(lo);
            dl->AddRectFilled(ImVec2(bx + 1.0f, y0), ImVec2(bx + barW - 1.0f, y1),
                              withAlpha(kZoneCols[z], alpha));
         }
      };
      auto drawChannel = [&](float bx, float peak, float rms, float hold) {
         dl->PushClipRect(ImVec2(bx, barTop), ImVec2(bx + barW, barBot), true);
         fillZones(bx, LevelToDb(peak), isLight ? 90 : 80);
         fillZones(bx, LevelToDb(rms), isLight ? 235 : 225);
         // LED segmentation: a 1px gap every 3px, in the scope background.
         const ImU32 gapCol = withAlpha(ScopeBgCol(), tok::sampler_audio_meter_visualizer_with_alpha_alpha);
         for (float gy = barBot - 3.0f; gy > barTop; gy -= 3.0f)
            dl->AddLine(ImVec2(bx, gy), ImVec2(bx + barW, gy), gapCol, tok::sampler_audio_meter_visualizer_stroke);
         const float holdDb = LevelToDb(hold);
         if (holdDb > -60.0f)
         {
            const float hy = yOf(holdDb);
            dl->AddRectFilled(ImVec2(bx + 1.0f, hy - 1.0f), ImVec2(bx + barW - 1.0f, hy + 1.0f), zoneCol(holdDb));
         }
         dl->PopClipRect();
      };
      drawChannel(lx, n->PeakL(), n->RmsL(), n->PeakHoldL());
      drawChannel(rx, n->PeakR(), n->RmsR(), n->PeakHoldR());

      // Max-peak readouts, one per bar. Red box once that channel clipped.
      auto drawReadout = [&](float bx, float maxPeak, bool clipped) {
         const ImVec2 a(bx, readTop), b(bx + barW, readTop + readH);
         dl->AddRectFilled(a, b, clipped ? kRed : slotCol, tok::radius_cell);
         char buf[12];
         FormatDb(buf, sizeof(buf), maxPeak);
         const ImVec2 ts = textSize(buf);
         const ImU32 txt = clipped ? tok::Role(tok::col::ink_white)
                                   : maxPeak > 1e-5f ? ImGui::GetColorU32(ImGuiCol_Text) : ScopeTextCol();
         text(ImVec2(bx + (barW - ts.x) * 0.5f, readTop + (readH - ts.y) * 0.5f), txt, buf);
      };
      drawReadout(lx, n->MaxPeakL(), n->ClipL());
      drawReadout(rx, n->MaxPeakR(), n->ClipR());
      {
         const ImVec2 ts = textSize("pk");
         text(ImVec2(scaleCx - ts.x * 0.5f, readTop + (readH - ts.y) * 0.5f), ScopeTextCol(), "pk");
      }

      // Channel captions under the bars; "dB" under the scale.
      auto caption = [&](float cx, const char* s) {
         const ImVec2 ts = textSize(s);
         text(ImVec2(cx - ts.x * 0.5f, barBot + tok::space_1_25), ScopeTextCol(), s);
      };
      caption(lx + barW * 0.5f, "L");
      caption(rx + barW * 0.5f, "R");
      caption(scaleCx, "dB");

      AudioViz::Border(dl, origin, br);

      ImGui::SetCursorScreenPos(origin);
      UiInteract::Hit("##audiometer", ImVec2(w, h));
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
         n->ResetPeaks();
      if (ImGui::IsItemHovered())
      {
         char l[12], r[12], buf[64];
         FormatDb(l, sizeof(l), n->RmsL());
         FormatDb(r, sizeof(r), n->RmsR());
         snprintf(buf, sizeof(buf), "L %s  R %s", l, r);
         SetAudioReadout("rms", buf);
      }
   }
   // ui-content-end


   void DrawAudioMeterBody(GraphNode& gn, AudioMeterNode* n)
   {
      using namespace AudioMeterScale;
      char stat[64];
      if (!n->HasInput())
         snprintf(stat, sizeof(stat), "no input");
      else if (n->ClipL() || n->ClipR())
         snprintf(stat, sizeof(stat), "CLIP %s%s - click to reset", n->ClipL() ? "L" : "", n->ClipR() ? "R" : "");
      else if (n->PeakL() > 1e-5f || n->PeakR() > 1e-5f)
      {
         char l[12], r[12];
         FormatDb(l, sizeof(l), n->PeakL());
         FormatDb(r, sizeof(r), n->PeakR());
         snprintf(stat, sizeof(stat), "L %s  R %s dB", l, r);
      }
      else
         snprintf(stat, sizeof(stat), "no signal");

      BeginAudioBody(gn.index, gn.category, kAudioNarrowWidth, stat);
      Ui::Spacer(Ui::Space::S1);

      // Three kKnobLarge knob rows tall - 1.5x Limiter's gain-reduction
      // meter (two rows, DrawLimiterBody). At the Limiter's height the
      // -48..0 span was too short to read a level against the ticks.
      const float rowH = kKnobLarge + tok::space_1 + ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y;
      const float meterH = tok::sampler_meter_h_ratio * rowH;
      DrawAudioMeterVisualizer(n, gAudioContentX, ImGui::GetCursorScreenPos().y, gAudioContentW, meterH);

      EndAudioBody();
   }


   void DrawGainBody(GraphNode& gn, GainNode* n)
   {
      // One param, so §7's "a one-param node is visually smaller" holds. A
      // knob, not the Mixer-strip fader this used to be: a lone control with
      // no neighbours to compare against gets none of the "read several
      // levels as a balance at a glance" benefit a fader row earns, so it
      // reverts to the app's default control.
      char stat[48];
      snprintf(stat, sizeof(stat), "%s \xc2\xb7 %s", UiFmt::DbOffset(n->gainDb).c,
               n->Level() > 0.0005f ? "passing" : "silent");
      BeginAudioBody(gn.index, gn.category, kAudioNarrowWidth, stat);
      Ui::Spacer(Ui::Space::S1);

      AudioKnobRow row(1, kKnobLarge);
      row.Knob("gain", &n->gainDb, params::Gain::gain_db_lo, params::Gain::gain_db_hi, "%.1f dB", kKnobLarge, /*dbTaper=*/true);
      row.End();
      EndAudioBody();
   }


   void DrawAudioFeedbackBody(GraphNode& gn, AudioFeedbackNode* n)
   {
      char stat[64];
      snprintf(stat, sizeof(stat), "%s \xc2\xb7 %s \xc2\xb7 %s",
               UiFmt::F2(n->gain).c, UiFmt::Hz(n->damping).c, n->Level() > 0.0005f ? "looping" : "idle");
      BeginAudioBody(gn.index, gn.category, kAudioNarrowWidth, stat);
      Ui::Spacer(Ui::Space::S1);

      AudioKnobRow row(tok::fx_spectrum_slide_body_audio_knob_row_layout, kKnobSmall);
      row.Knob("gain", &n->gain, AudioFeedbackNode::kMinGain, AudioFeedbackNode::kMaxGain, "%.2f", kKnobSmall);
      row.Knob("damping", &n->damping, AudioFeedbackNode::kMinDampingHz, AudioFeedbackNode::kMaxDampingHz, "%.0f Hz", kKnobSmall, /*dbTaper=*/false, /*freqTaper=*/true);
      row.End();
      ModCheckbox("safety limit", &n->safetyLimit);
      EndAudioBody();
   }


   namespace
   {
      using BlendAudioBodyRow = params::Row<BlendAudioNode>;
   }

   void DrawBlendAudioBody(GraphNode& gn, BlendAudioNode* n)
   {
      char stat[48];
      const int pctB = (int)std::lround(n->blend * 100.0f);
      snprintf(stat, sizeof(stat), "A <-> B   %s", UiFmt::Pct(pctB).c);
      BeginAudioBody(gn.index, gn.category, kAudioNarrowWidth, stat);
      Ui::Spacer(Ui::Space::S1);

      AudioKnobRow row(1, kKnobLarge);
      Ui::DrawKnob(row, n, BlendAudioBodyRow::Knob<&BlendAudioNode::blend>("blend", 0.0f, 1.0f).Fmt("%.2f").Size(kKnobLarge));
      row.End();
      EndAudioBody();
   }


   // The sampler's numeric grid, shared with Generate Samples so the two read
   // as one family. Draw order is the pin numbering: do not reorder.
   void DrawSamplerParamGrid(SamplerNode* n)
   {
      // finetune/pitch and speed/volume pair up at half-width each, the
      // same two-per-row rhythm every other slider body in this file uses.
      // start/end duplicate the two waveform handles as exact numeric
      // fields - the picture is for "roughly where", these are for "exactly
      // where", and each stays in sync with the other since both write the
      // same n->start/n->end.
      AudioSlider("finetune", &n->finetune, params::Sampler::finetune_lo, params::Sampler::finetune_hi, "%.0f c", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("pitch", &n->pitch, params::Sampler::pitch_lo, params::Sampler::pitch_hi, "%.1f st", AudioHalfWidth());
      AudioSlider("speed", &n->speed, params::Sampler::speed_lo, params::Sampler::speed_hi, "%.2fx", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("volume", &n->volume, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      if (AudioSlider("start", &n->start, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->start = std::min(n->start, n->end - 0.01f);
         n->position = std::clamp(n->position, n->start, n->end);
      }
      FormParts::Inline();
      if (AudioSlider("end", &n->end, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->end = std::max(n->end, n->start + 0.01f);
         n->position = std::clamp(n->position, n->start, n->end);
      }
      if (AudioSlider("position", &n->position, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
         n->position = std::clamp(n->position, n->start, n->end);
      FormParts::Inline();
      AudioSlider("decay", &n->decay, params::Sampler::decay_lo, params::Sampler::decay_hi, "%.2f s", AudioHalfWidth(), LogTaper::PosToValue, LogTaper::ValueToPos);

      // fade in / fade out close the grid as a pair. They are ms lengths
      // applied at the start and end of every pass through the range (loop
      // lap, ping-pong leg, one-shot), so they are always live - no greying.
      // Draw order is the pin numbering: they take the ordinals the old
      // single "loop xfade" row used (8) and the next (9).
      AudioSlider("fade in", &n->fadeIn, params::Sampler::fade_in_lo, params::Sampler::fade_in_hi, "%.0f ms", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("fade out", &n->fadeOut, params::Sampler::fade_out_lo, params::Sampler::fade_out_hi, "%.0f ms", AudioHalfWidth());
   }


   // A sample player: load a file, record from the audio input pin, scrub/
   // audition by clicking the waveform, drag its two edge handles to trim
   // the playback/loop range, and play back one-shot or looping (forward,
   // reversed, or ping-ponging) with independent pitch/finetune/speed/
   // volume. Also the drop target when a sample is dragged onto this node's
   // body from the Samples search panel (see gSampleDragActive) - same
   // LoadFile() either way.
   //
   // Sliders rather than knobs (per reference: Amigo/Bespoke-style sample
   // players read as one flat control strip, not a cluster of dials), and a
   // waveform tall enough to actually judge a transient against - a sampler
   // lives or dies on "where does this sample start", and a 64px strip was
   // too short to place that by eye.
   void DrawSamplerBody(GraphNode& gn, SamplerNode* n)
   {
      char stat[160];
      if (!n->FileName().empty())
         snprintf(stat, sizeof(stat), "%s  -  %s", n->FileName().c_str(), n->Status().c_str());
      else
         snprintf(stat, sizeof(stat), "%s", n->Status().c_str());
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      // Load / Record / Audition share the row with the three 44 pt mode toggles at its right edge.
      const float thirdW = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x * tok::sampler_body_ratio - tok::sampler_third_w_lg * tok::sampler_third_w_sm) / tok::sampler_third_w_ratio;
      if (ActionButton::Draw("Load...", ImVec2(thirdW, 0)))
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            n->LoadFile(path);
         }
      }
      // Dropping a sample from the Samples search panel directly onto this
      // node's body is handled at the canvas level (see gSampleDragActive),
      // not through ImGui's native drag-drop payload API - the drag source
      // is a manually-tracked mouse drag, not a BeginDragDropSource/
      // SetDragDropPayload pair, since the drop target here is really
      // "whichever node the drop lands on", resolved once in one place
      // rather than duplicated as a per-node-type accept.
      FormParts::Inline();
      const bool recording = n->IsRecording();
      if (ActionButton::Draw(recording ? "Stop##rec" : "Record", ImVec2(thirdW, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         PushUndoCheckpoint();
         if (recording)
            n->StopRecording();
         else
            n->StartRecording();
      }

      // Audition control, independent of the transport and any note cable -
      // it only ever touches the self lane's dedicated voice (see
      // SamplerNode.h), never a note-lane voice, so it can't be cut off by
      // or cut off an incoming note. With loop (or free-running/no note
      // cable) a triggered voice sounds forever, and clicking the waveform
      // again only retriggers from a new point rather than silencing it, so
      // there needs to be a dedicated way to stop it.
      FormParts::Inline();
      const bool playing = n->IsPlaying();
      if (ActionButton::Draw(playing ? "Stop##aud" : "Audition", ImVec2(thirdW, 0), (playing) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         if (playing)
            n->StopPreview();
         else
            n->TriggerPreview(n->start);
      }
      // A plain ImGui tooltip here would land offset from the cursor, proportional
      // to the node editor's zoom/pan - see gAudioReadout's comment for why every
      // hover explanation in this file goes through the fixed readout strip instead.
      if (ImGui::IsItemHovered())
         SetAudioReadout("#", "previews this node only - space starts the patch");

      // loop/reverse/ping-pong right-aligned on the same row, so the top of
      // the body reads as one bar rather than stacked controls fighting for
      // the same strip of height. Pill toggles (AudioToggleButton), not
      // checkboxes - see its comment for why.
      //
      // Anchored off gAudioContentX/gAudioContentW (the node's fixed
      // declared width from BeginAudioBody), not GetContentRegionAvail() -
      // avail tracks the node's *live* current width, which sits flush
      // against imgui-node-editor's own resize-drag hit-zone at the node's
      // right edge. A row right-justified against that live edge overlaps
      // that hit-zone, so a drag starting on/near these buttons got read as
      // a node-resize instead of a click, and the row (laid out from the
      // stale pre-resize width) visibly lagged behind it. Every other
      // control in this file already anchors off the fixed content width
      // for exactly this reason.
      FormParts::Inline();
      const float toggleW = tok::sampler_toggle_w;
      const float modsW = toggleW * tok::sampler_mods_w_ratio + ImGui::GetStyle().ItemSpacing.x * tok::sampler_s_mods_w;
      const ImVec2 rowScreenPos = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - modsW, rowScreenPos.y));
      bool loopBool = n->loop;
      if (AudioToggleButton("loop##samplerLoop", &loopBool))
      {
         PushUndoCheckpoint();
         n->loop = loopBool;
      }
      FormParts::Inline();
      bool reverseBool = n->reverse;
      if (AudioToggleButton("rev##samplerReverse", &reverseBool))
      {
         PushUndoCheckpoint();
         n->reverse = reverseBool;
      }
      FormParts::Inline();
      bool pingpongBool = n->pingpong;
      if (AudioToggleButton("p-p##samplerPingpong", &pingpongBool))
      {
         PushUndoCheckpoint();
         n->pingpong = pingpongBool;
      }

      // Read-only status word, right-aligned on its own line: what's
      // actually making this node sound right now. A note cable takes
      // priority in the label since that's the more specific/interesting
      // state; "auditioning" only shows when nothing's patched into notes
      // and the self voice is user- rather than transport-owned (see
      // SamplerNode.h's IsAuditioning()). No new toggle or param - purely a
      // reflection of change 3's published state.
      {
         const bool noteConnected = n->noteInput.IsConnected();
         char status[32];
         if (noteConnected)
            snprintf(status, sizeof(status), "notes \xc2\xb7 %d", n->ActiveNoteCount());
         else if (n->IsAuditioning())
            snprintf(status, sizeof(status), "auditioning");
         else
            snprintf(status, sizeof(status), "%s",
                     Transport::Instance().IsPlaying() ? "auto \xc2\xb7 running" : "auto \xc2\xb7 press space");

         const ImVec2 textSize = ImGui::CalcTextSize(status);
         const ImVec2 rowPos = ImGui::GetCursorScreenPos();
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - textSize.x, rowPos.y));
         ImGui::TextColored(tok::RoleV4(tok::col::text_secondary), "%s", status);
      }

      Ui::Spacer(Ui::Space::S1_5);
      DrawSamplerWaveform(n, 140.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      DrawSamplerParamGrid(n);

      EndAudioBody();
   }


   // Generate Samples: laid out like the sample player. The top row swaps
   // Load / Record / Audition for the part (synths, pads, plucks, percussion,
   // drums), generate and export wav; loop / rev / p-p sit on their own row.
   // Below: variation, length, tempo source, the waveform, then the sampler's
   // own numeric grid. There is no seed control: generate rolls a new seed
   // each press, and the seed that made the loop is in the status line.
   void DrawGenerateSamplesBody(GraphNode& gn, GenerateSamplesNode* n)
   {
      using State = GenerateSamplesNode::State;
      const State state = n->GetState();
      char stat[160];
      switch (state)
      {
         case State::Empty: snprintf(stat, sizeof(stat), "pick a part and generate"); break;
         case State::Generating: snprintf(stat, sizeof(stat), "generating %s", UiFmt::Pct((int)(n->Progress() * 100.0f)).c); break;
         case State::Ready:
            snprintf(stat, sizeof(stat), "%s, %s", n->MadeLabel().c_str(), UiFmt::Bpm(n->madeBpm).c);
            break;
         case State::Stale: snprintf(stat, sizeof(stat), "settings changed"); break;
         case State::Failed: snprintf(stat, sizeof(stat), "could not make one, generate again"); break;
      }
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      // The parts, melodic then rhythmic then effects; "all" stays in the engine but is not offered.
      using P = SampleStyles::Part;
      static const P kParts[] = { P::Synths, P::Keys, P::Piano, P::Leads, P::Strings, P::Winds, P::Pads, P::Plucks, P::Textures, P::Bass, P::Drums,
                                  P::Kicks, P::Snares, P::Hats, P::Toms, P::Percussion, P::Fx, P::Foley };
      static std::vector<std::string> partNames;
      if (partNames.empty())
         for (SampleStyles::Part p : kParts)
            partNames.push_back(SampleStyles::PartName(p));
      int partIdx = 0;
      for (int i = 0; i < (int)(sizeof(kParts) / sizeof(kParts[0])); i++)
         if ((int)kParts[i] == n->part)
            partIdx = i;

      const float gap = ImGui::GetStyle().ItemSpacing.x;
      const float thirdW3 = (AudioFullWidth() - gap * tok::sampler_generate_samples_body_ratio) / tok::sampler_third_w3_ratio;
      AudioBareDropdown("genPart", partNames, partIdx, [n](int i) { PushUndoCheckpoint(); n->part = (int)kParts[i]; }, thirdW3);
      if (ImGui::IsItemHovered())
         SetAudioReadout("part", "synths, keys, leads, pads, plucks, textures, bass, drums, kicks, snares, hats, toms, percussion, fx or foley");
      FormParts::Inline();
      if (state == State::Generating)
      {
         if (ActionButton::Draw("cancel##gen", ImVec2(thirdW3, 0), ActionButton::Kind::Record))
            n->Cancel();
      }
      else if (ActionButton::Draw("generate##gen", ImVec2(thirdW3, 0), ActionButton::Kind::Primary))
      {
         PushUndoCheckpoint();
         n->RollSeed();
         n->Generate();
      }
      if (ImGui::IsItemHovered())
         SetAudioReadout("#", "makes a new one each press");
      FormParts::Inline();
      // A loop made in this session can be exported; one reloaded from a patch has to be generated again.
      Ui::BeginDisabled(!n->HasLoopToExport());
      if (ActionButton::Draw("export wav##gen", ImVec2(thirdW3, 0)))
      {
         const std::string path = Platform::SaveWavDialog(n->ExportName());
         if (!path.empty())
            n->ExportWav(path);
      }
      Ui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         SetAudioReadout("#", "saves the loop as a .wav anywhere you choose");

      // The steadiest note of the loop, as a Sampler in tune across the keys.
      Ui::BeginDisabled(!n->HasLoopToExport());
      if (ActionButton::Draw("make instrument##gen", ImVec2(thirdW3, 0)))
      {
         PushUndoCheckpoint();
         const ImVec2 spawn = FindFreeSpawnPosition(gViewCenterCanvas);
         if (GraphNode* made = SpawnNode("Sampler", "Synths", spawn.x, spawn.y))
         {
            std::string said;
            if (auto* sampler = dynamic_cast<SamplerNode*>(made->node.get()))
               if (n->MakeInstrument(AudioRecordings::GenerateFilePath("instrument"), *sampler, said))
                  Notices::Post(Notices::Level::Info, "instrument", "instrument made", said);
            gPatchDirty = true;
         }
      }
      Ui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         SetAudioReadout("#", "puts the loop's steadiest note in a Sampler, in tune on the keys");

      AudioSlider("variation", &n->variation, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      {
         // Length: a loop is 1, 2, 4 or 8 bars, nothing between.
         static const std::vector<std::string> barNames = { "1 bar", "2 bars", "4 bars", "8 bars" };
         static const int choices[] = { 1, 2, 4, 8 }; // static: the popup runs after this frame body, so the pick cannot capture a local
         int barIdx = 2;
         for (int i = 0; i < 4; i++)
            if (n->bars == choices[i])
               barIdx = i;
         AudioBareDropdown("genBars", barNames, barIdx, [n](int i) { PushUndoCheckpoint(); n->bars = choices[i]; }, AudioHalfWidth());
         if (ImGui::IsItemHovered())
            SetAudioReadout("length", "loop length in bars");
      }
      // Tempo and scale: each the transport's, or left to the sound.
      {
         bool tempo = n->followTransport, scale = n->followScale;
         if (AudioToggleButton("follow tempo##genFollowTempo", &tempo, AudioHalfWidth()))
         {
            PushUndoCheckpoint();
            n->followTransport = tempo;
         }
         if (ImGui::IsItemHovered())
            SetAudioReadout("follow tempo", "on: the transport's tempo; off: the sound picks its own");
         FormParts::Inline();
         if (AudioToggleButton("follow scale##genFollowScale", &scale, AudioHalfWidth()))
         {
            PushUndoCheckpoint();
            n->followScale = scale;
         }
         if (ImGui::IsItemHovered())
            SetAudioReadout("follow scale", "on: the transport's key and scale; off: the sound picks its own");
      }

      {
         // loop / rev / p-p, the sampler's own playback toggles, in thirds.
         const float thirdW = (AudioFullWidth() - gap * tok::sampler_generate_samples_body_ratio) / tok::sampler_third_w_ratio;
         bool loopBool = n->loop, reverseBool = n->reverse, pingpongBool = n->pingpong;
         if (AudioToggleButton("loop##genLoop", &loopBool, thirdW))
         {
            PushUndoCheckpoint();
            n->loop = loopBool;
         }
         FormParts::Inline();
         if (AudioToggleButton("rev##genReverse", &reverseBool, thirdW))
         {
            PushUndoCheckpoint();
            n->reverse = reverseBool;
         }
         FormParts::Inline();
         if (AudioToggleButton("p-p##genPingpong", &pingpongBool, thirdW))
         {
            PushUndoCheckpoint();
            n->pingpong = pingpongBool;
         }
      }

      Ui::Spacer(Ui::Space::S1_5);
      if (state == State::Empty || state == State::Failed || (state == State::Generating && n->waveformCacheCount == 0))
      {
         const ImVec2 p = ImGui::GetCursorScreenPos();
         Ui::Claim(ImVec2(AudioFullWidth(), tok::sampler_generate_samples_spacer_h_lg));
         EmptyState::Draw(p, ImVec2(p.x + AudioFullWidth(), p.y + tok::sampler_generate_samples_body_span),
                          state == State::Generating ? T("Generating") : state == State::Failed ? T("Could not make one") : T("No sample yet"),
                          state == State::Failed ? T("Generate again") : state == State::Generating ? nullptr : T("Pick a part and generate"));
      }
      else
         DrawSamplerWaveform(n, 140.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      DrawSamplerParamGrid(n);

      EndAudioBody();
   }



   // Custom node body for the Slicer.
   //
   // Draw order below IS the modulation-pin numbering (ModSlider and
   // RegisterDiscreteParam both take paramIndex = gParamCounter++), so new
   // params are appended at the end forever - reordering silently rewires
   // every saved patch's modulation cables.
   //
   // Row order (all two-column, each cell exactly AudioHalfWidth()):
   //    1: slice by (dropdown) | onsets
   //    2: division (dropdown) | sensitivity
   //    3: pitch               | finetune
   //    4: attack              | decay        <- the envelope pair, adjacent
   //    5: speed               | volume
   //    6: crossthrough (cbox) | (deliberately empty)
   //
   // Pillars: P1 every control sits on the two-column grid (the button strip
   // is the one deliberate full-width row); P2 the crossthrough checkbox uses
   // ModCheckbox, which passes ImGui::GetFrameHeight() to
   // DrawDiscreteParamPin and so centres its modulation dot with no per-node
   // offset code (same idiom as DrawWavetableBody's engine on/off); P3 both
   // selectors and the checkbox occupy the left column of their rows, so the
   // left edge reads as one non-slider column; P5 the mode swap greys the
   // inactive control instead of removing its cell, so no cell ever moves;
   // P6 eleven controls is odd, so exactly one cell must be spare - it is the
   // far-right of the last row, P6's sanctioned position, rather than the
   // ragged full-width `volume` row this used to end on; P10 the dropdowns
   // and the checkbox go through the shared AudioBareDropdown /
   // PushCheckboxStyle theming, never a hand-rolled colour; P11 everything
   // numeric goes to the readout strip. P4 does not apply - a Synths node
   // has no `mix`.
   //
   // Discrete params (the two dropdowns and the checkbox) are allocated from
   // kDiscreteParamBase and keyed by label hash, NOT from gParamCounter, so
   // adding the checkbox shifts no float pin ordinal.
   void DrawSlicerBody(GraphNode& gn, SlicerNode* n)
   {
      static const std::vector<std::string> kSliceByNames = { "onsets", "grid" };
      static const std::vector<std::string> kDivisionNames = [] {
         std::vector<std::string> v;
         for (int i = 0; i < kSlicerNumDivisions; i++)
            v.push_back(kSlicerDivisionNames[i]);
         return v;
      }();

      const int sliceCount = n->SliceCount();
      char stat[192];
      if (!n->FileName().empty())
         snprintf(stat, sizeof(stat), "%s  -  %d slice%s  -  %s", n->FileName().c_str(), sliceCount,
                  sliceCount == 1 ? "" : "s", n->sliceBy == 0 ? "onsets" : "grid");
      else
         snprintf(stat, sizeof(stat), "%s  -  %s", n->Status().c_str(),
                  n->sliceBy == 0 ? "onsets" : "grid");
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      // Button strip - the one deliberate full-width row (P1's exception).
      // Load / Record / Audition share the row with the three 44 pt mode toggles at its right edge.
      const float thirdW = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x * tok::sampler_slicer_body_ratio - tok::sampler_slicer_third_w_lg * tok::sampler_slicer_third_w_sm) / tok::sampler_third_w_ratio;
      if (ActionButton::Draw("Load...", ImVec2(thirdW, 0)))
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            n->LoadFile(path);
         }
      }
      FormParts::Inline();
      const bool recording = n->IsRecording();
      if (ActionButton::Draw(recording ? "Stop##rec" : "Record", ImVec2(thirdW, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         PushUndoCheckpoint();
         if (recording)
            n->StopRecording();
         else
            n->StartRecording();
      }

      FormParts::Inline();
      const bool playing = n->IsPlaying();
      if (ActionButton::Draw(playing ? "Stop##aud" : "Audition", ImVec2(thirdW, 0), (playing) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         if (playing)
            n->StopPreview();
         else
            n->TriggerSlicePreview(-1);
      }
      if (ImGui::IsItemHovered())
         SetAudioReadout("#", "plays the whole sample on this node's own voice");

      FormParts::Inline();
      Ui::BeginDisabled(n->FileName().empty() || n->sliceBy != 0);
      if (ActionButton::Draw("re-slice", ImVec2(tok::sampler_re_slice_x, 0)))
      {
         PushUndoCheckpoint();
         n->ReSlice();
      }
      Ui::EndDisabled();
      if (ImGui::IsItemHovered())
         SetAudioReadout("#", "re-runs transient detection at the current sensitivity");

      Ui::Spacer(Ui::Space::S1_5);
      DrawSlicerWaveform(n, 140.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      const bool onsetMode = (n->sliceBy == 0);
      const float halfW = AudioHalfWidth();
      const float gap = ImGui::GetStyle().ItemSpacing.x;

      // Row 1: slice by | onsets. Row 2: division | sensitivity.
      // Both selectors sit in the left column of consecutive rows (P3), and
      // the two mode-specific controls keep their own permanent cells so
      // switching modes never moves the grid (P5).
      {
         const float x0 = gAudioContentX;
         const float y = ImGui::GetCursorScreenPos().y;
         ImGui::SetCursorScreenPos(ImVec2(x0, y));
         AudioBareDropdown("slice by##slicerSliceBy", kSliceByNames, n->sliceBy,
                           [n](int i) { PushUndoCheckpoint(); n->sliceBy = i; }, halfW);
         ImGui::SetCursorScreenPos(ImVec2(x0, y));
         Ui::Claim(ImVec2(halfW, ImGui::GetFrameHeight()));
      }
      FormParts::Inline();
      Ui::BeginDisabled(!onsetMode);
      if (AudioSliderInt("count", &n->onsets, 1, SlicerNode::kMaxSlices, halfW))
         n->onsets = std::clamp(n->onsets, 1, SlicerNode::kMaxSlices);
      Ui::EndDisabled();

      {
         const float x0 = gAudioContentX;
         const float y = ImGui::GetCursorScreenPos().y;
         ImGui::SetCursorScreenPos(ImVec2(x0, y));
         Ui::BeginDisabled(onsetMode);
         AudioBareDropdown("division##slicerDivision", kDivisionNames, n->division,
                           [n](int i) { PushUndoCheckpoint(); n->division = i; }, halfW);
         Ui::EndDisabled();
         ImGui::SetCursorScreenPos(ImVec2(x0, y));
         Ui::Claim(ImVec2(halfW, ImGui::GetFrameHeight()));
      }
      FormParts::Inline();
      Ui::BeginDisabled(!onsetMode);
      AudioSlider("sensitivity", &n->sensitivity, params::Slicer::sensitivity_lo, params::Slicer::sensitivity_hi, "%.0f%%", halfW);
      Ui::EndDisabled();

      AudioSlider("pitch", &n->pitch, params::Slicer::pitch_lo, params::Slicer::pitch_hi, "%.1f st", halfW);
      FormParts::Inline();
      AudioSlider("finetune", &n->finetune, params::Slicer::finetune_lo, params::Slicer::finetune_hi, "%.0f c", halfW);

      // attack extends the hidden 2 ms de-click ramp rather than adding a
      // second envelope, so 0 is exactly the old (instant) behaviour. The
      // skew puts 100 ms at 12 o'clock over the 0..500 throw.
      AudioSlider("attack", &n->attack, params::Slicer::attack_lo, params::Slicer::attack_hi, "%.1f ms", halfW,
                  SkewAttack100Taper::PosToValue, SkewAttack100Taper::ValueToPos);
      FormParts::Inline();
      // decay owns the ENVELOPE only. The top of its throw is a no-decay
      // detent - the slice holds at full level after its attack. Where it
      // stops is `crossthrough`'s business, not decay's.
      const char* decayFmt = (n->decay >= SlicerNode::kDecayInfinite) ? "hold" : "%.0f ms";
      AudioSlider("decay", &n->decay, params::Slicer::decay_lo, params::Slicer::decay_hi, decayFmt, halfW, LogTaper::PosToValue,
                  LogTaper::ValueToPos);

      // speed is exponential (linear in log2) so 1.0x sits at the middle of
      // the 0.25..4 throw instead of a quarter of the way along it.
      AudioSlider("speed", &n->speed, params::Slicer::speed_lo, params::Slicer::speed_hi, "%.2fx", halfW, LogTaper::PosToValue,
                  LogTaper::ValueToPos);
      FormParts::Inline();
      AudioSlider("volume", &n->volume, 0.0f, 1.0f, "%.2f", halfW);

      // Row 6, left cell only: the right cell is the one deliberate spare
      // (P6). The `bool tmp` dance is required - ModCheckbox reports a
      // modulator-driven flip only through its return value.
      {
         const float y = ImGui::GetCursorScreenPos().y;
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX, y));
         bool cross = n->crossthrough;
         bool crossUserChanged = false;
         if (ModCheckbox("crossthrough##slicerCrossthrough", &cross, &crossUserChanged))
         {
            if (crossUserChanged) // a cable flip writes the value but never checkpoints
               PushUndoCheckpoint();
            n->crossthrough = cross;
         }
         if (ImGui::IsItemHovered())
            SetAudioReadout("crossthrough",
                            n->crossthrough ? "slices run past their own boundary"
                                            : "each slice stops at the next onset");
      }
      (void)gap;

      EndAudioBody();
   }


   // Custom node body for PaulStretch
   void DrawPaulStretchBody(GraphNode& gn, PaulStretchNode* n)
   {
      char stat[160];
      if (!n->FileName().empty())
         snprintf(stat, sizeof(stat), "%s  -  %s", n->FileName().c_str(), n->Status().c_str());
      else
         snprintf(stat, sizeof(stat), "%s", n->Status().c_str());
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      // Load / Record / Audition share the row with the three 44 pt mode toggles at its right edge.
      const float thirdW = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x * tok::sampler_paul_stretch_body_ratio - tok::sampler_paul_stretch_third_w_lg * tok::sampler_paul_stretch_third_w_sm) / tok::sampler_third_w_ratio;
      if (ActionButton::Draw("Load...", ImVec2(thirdW, 0)))
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            n->LoadFile(path);
         }
      }
      FormParts::Inline();
      const bool recording = n->IsRecording();
      if (ActionButton::Draw(recording ? "Stop##rec" : "Record", ImVec2(thirdW, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         PushUndoCheckpoint();
         if (recording)
            n->StopRecording();
         else
            n->StartRecording();
      }

      FormParts::Inline();
      const bool playing = n->IsPlaying();
      if (ActionButton::Draw(playing ? "Stop##aud" : "Audition", ImVec2(thirdW, 0), (playing) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         if (playing)
            n->StopPreview();
         else
            n->TriggerPreview(n->start);
      }

      FormParts::Inline();
      const float toggleW = tok::sampler_toggle_w;
      const float modsW = toggleW;
      const ImVec2 rowScreenPos = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - modsW, rowScreenPos.y));
      bool loopBool = n->loop;
      if (AudioToggleButton("loop##paulstretchLoop", &loopBool))
      {
         PushUndoCheckpoint();
         n->loop = loopBool;
      }

      Ui::Spacer(Ui::Space::S1_5);
      DrawPaulStretchWaveform(n, 130.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      AudioSlider("stretch", &n->stretch, params::PaulStretch::stretch_lo, params::PaulStretch::stretch_hi, "%.1fx", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("phase rand", &n->phaseRand, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      static const std::vector<std::string> sWinSizeNames = {
         "2048 (46ms)", "4096 (93ms)", "8192 (186ms)", "16384 (372ms)",
         "32768 (743ms)", "65536 (1.49s)", "131072 (2.97s)"
      };
      AudioBareDropdown("paulWinSize", sWinSizeNames, n->windowSizeIndex,
                        [n](int idx) {
                           PushUndoCheckpoint();
                           n->windowSizeIndex = idx;
                        }, AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("volume", &n->volume, params::PaulStretch::volume_lo, params::PaulStretch::volume_hi, "%.2f", AudioHalfWidth());

      AudioSlider("pitch", &n->pitchShift, params::PaulStretch::pitch_shift_lo, params::PaulStretch::pitch_shift_hi, "%.1f st", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("finetune", &n->fineTune, params::PaulStretch::fine_tune_lo, params::PaulStretch::fine_tune_hi, "%.0f c", AudioHalfWidth());

      AudioSlider("freq shift", &n->freqShift, params::PaulStretch::freq_shift_lo, params::PaulStretch::freq_shift_hi, "%.0f Hz", AudioHalfWidth());
      FormParts::Inline();
      // Int params go through AudioSliderInt, never a float copy on the
      // stack: the slider registers the pointer it is given, and next frame's
      // modulation pass reads and writes through it after this frame is gone.
      AudioSliderInt("unison", &n->unison, 1, 8, AudioHalfWidth(), "%.0f v");

      Ui::BeginDisabled((n->unison <= 1) && !gParamRegisterOnly);
      AudioSlider("detune", &n->detune, params::PaulStretch::detune_lo, params::PaulStretch::detune_hi, "%.1f c", AudioHalfWidth());
      Ui::EndDisabled();
      FormParts::Inline();
      if (AudioSlider("position", &n->position, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->position = std::clamp(n->position, std::min(n->start, n->end), std::max(n->start, n->end));
         n->Seek(n->position);
      }

      if (AudioSlider("start", &n->start, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->start = std::min(n->start, n->end - 0.01f);
         n->position = std::clamp(n->position, n->start, n->end);
      }
      FormParts::Inline();
      if (AudioSlider("end", &n->end, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->end = std::max(n->end, n->start + 0.01f);
         n->position = std::clamp(n->position, n->start, n->end);
      }

      EndAudioBody();
   }


   // Decimated waveform + partial-spectrum strip for Molder, cached on the
   // node (rebuilt only when a new render/analysis lands - see
   // MolderNode::RebuildWaveformCache/RebuildPartialCache), never
   // recomputed per frame.
   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawMolderWaveform(MolderNode* n, float h, float width)
   {
      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      const bool hasSample = n->waveformCacheCount > 0;

      // Body click-catcher first (see DrawSamplerWaveform's comment on
      // overlap ordering) - the two range-handle grab-zones are added after,
      // at the same screen position, and only receive input because this
      // opts in via SetNextItemAllowOverlap() before being submitted.
      ImGui::SetNextItemAllowOverlap();
      ImGui::SetCursorScreenPos(origin);
      UiInteract::Hit("##molderwavebody", ImVec2(w, h));
      if (hasSample && ImGui::IsItemActivated())
      {
         const float frac = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, 0.0f, 1.0f);
         const float target = (frac < n->start || frac > n->end) ? n->start : frac;
         n->TriggerPreview(target);
      }

      const bool isLight = IsThemeLight();
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      const float midY = origin.y + h * 0.5f;
      AudioViz::MidLine(dl, origin.x, br.x, midY);

      if (hasSample)
      {
         const int count = n->waveformCacheCount;
         for (int i = 0; i < count; i++)
         {
            const float x = origin.x + w * (float)i / (float)count;
            const float barW = std::max(1.0f, w / (float)count);
            const float top = midY - n->waveformMax[i] * h * tok::sampler_top_ratio;
            const float bottom = midY - n->waveformMin[i] * h * tok::sampler_bottom_ratio;
            dl->AddRectFilled(ImVec2(x, top), ImVec2(x + barW, bottom),
                              isLight ? tok::Base(tok::col::accent, tok::sampler_fill_alpha_lg) : tok::Base(tok::col::accent_pale_muted_cool, tok::sampler_fill_alpha_lg));
         }

         // Dim whatever the start/end range excludes.
         const float startX = origin.x + w * std::clamp(n->start, 0.0f, 1.0f);
         const float endX = origin.x + w * std::clamp(n->end, 0.0f, 1.0f);
         const ImU32 dimCol = isLight ? tok::Base(tok::col::ink_white, tok::sampler_molder_waveform_ink_white_alpha) : tok::Base(tok::col::ink_black, tok::sampler_molder_waveform_ink_black_alpha);
         if (startX > origin.x)
            dl->AddRectFilled(origin, ImVec2(startX, br.y), dimCol);
         if (endX < br.x)
            dl->AddRectFilled(ImVec2(endX, origin.y), br, dimCol);

         const float px = origin.x + w * std::clamp(n->Playhead(), 0.0f, 1.0f);
         dl->AddLine(ImVec2(px, origin.y), ImVec2(px, br.y),
                     isLight ? tok::Base(tok::col::state_warn) : tok::Base(tok::col::role_modulation, tok::sampler_line_alpha_sm), tok::sampler_line_stroke_lg);

         dl->AddLine(ImVec2(startX, origin.y), ImVec2(startX, br.y),
                     isLight ? tok::Base(tok::col::state_ok_deep_vivid) : tok::Base(tok::col::state_ok, tok::sampler_line_alpha_md), tok::sampler_line_stroke_lg);
         dl->AddLine(ImVec2(endX, origin.y), ImVec2(endX, br.y),
                     isLight ? tok::Base(tok::col::state_err) : tok::Base(tok::col::viz_pink, tok::sampler_line_alpha_md), tok::sampler_line_stroke_lg);
      }
      else
      {
         EmptyState::DrawCaption(origin, br, n->IsAnalyzing() ? T("Analyzing...") : T("No sample loaded"));
      }
      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);

      if (hasSample)
      {
         const float handleW = tok::sampler_handle_w;
         const float startX = origin.x + w * std::clamp(n->start, 0.0f, 1.0f);
         const float endX = origin.x + w * std::clamp(n->end, 0.0f, 1.0f);

         const float grip = tok::sampler_grip;
         const float startGripX = std::clamp(startX, origin.x + grip * 0.5f, br.x - grip * 0.5f);
         const float endGripX = std::clamp(endX, origin.x + grip * 0.5f, br.x - grip * 0.5f);
         const ImU32 startCol = isLight ? tok::Base(tok::col::state_ok_deep_vivid) : tok::Base(tok::col::state_ok);
         const ImU32 endCol = isLight ? tok::Base(tok::col::state_err) : tok::Base(tok::col::viz_pink);
         dl->AddTriangleFilled(ImVec2(startGripX - grip * 0.5f, origin.y), ImVec2(startGripX + grip * 0.5f, origin.y), ImVec2(startGripX, origin.y + grip), startCol);
         dl->AddTriangleFilled(ImVec2(startGripX - grip * 0.5f, br.y), ImVec2(startGripX + grip * 0.5f, br.y), ImVec2(startGripX, br.y - grip), startCol);
         dl->AddTriangleFilled(ImVec2(endGripX - grip * 0.5f, origin.y), ImVec2(endGripX + grip * 0.5f, origin.y), ImVec2(endGripX, origin.y + grip), endCol);
         dl->AddTriangleFilled(ImVec2(endGripX - grip * 0.5f, br.y), ImVec2(endGripX + grip * 0.5f, br.y), ImVec2(endGripX, br.y - grip), endCol);

         const float startBtnX = std::clamp(startX - handleW * 0.5f, origin.x, br.x - handleW);
         const float endBtnX = std::clamp(endX - handleW * 0.5f, origin.x, br.x - handleW);

         ImGui::SetCursorScreenPos(ImVec2(startBtnX, origin.y));
         UiInteract::Hit("##molderstarthandle", ImVec2(handleW, h));
         if (ImGui::IsItemActivated())
            PushUndoCheckpoint();
         if (ImGui::IsItemActive())
            n->start = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, 0.0f, n->end - 0.01f);
         if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

         ImGui::SetCursorScreenPos(ImVec2(endBtnX, origin.y));
         UiInteract::Hit("##molderendhandle", ImVec2(handleW, h));
         if (ImGui::IsItemActivated())
            PushUndoCheckpoint();
         if (ImGui::IsItemActive())
            n->end = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, n->start + 0.01f, 1.0f);
         if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      }

      ImGui::SetCursorScreenPos(origin);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawMolderPartialBars(MolderNode* n, float h, float width)
   {
      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      const bool isLight = IsThemeLight();

      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      const int count = n->partialBarCount;
      if (count > 0)
      {
         float maxAmp = 1e-6f;
         for (int i = 0; i < count; i++)
            maxAmp = std::max(maxAmp, n->partialBars[i]);
         for (int i = 0; i < count; i++)
         {
            const float x = origin.x + w * (float)i / (float)count;
            const float barW = std::max(1.0f, w / (float)count - 1.0f);
            const float frac = std::clamp(n->partialBars[i] / maxAmp, 0.0f, 1.0f);
            const float top = br.y - frac * h;
            dl->AddRectFilled(ImVec2(x, top), ImVec2(x + barW, br.y),
                              isLight ? tok::Base(tok::col::role_expression, tok::sampler_fill_alpha_md) : tok::Base(tok::col::role_expression_pale_muted_mid, tok::sampler_fill_alpha_md));
         }
      }
      else
         AudioViz::IdleLabel(AudioViz::Frame{dl, origin, br}, "partials");
      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);

      // Draws into the draw list only, above - without this the cursor never
      // advances past `origin`, so everything drawn after this call (the
      // Dummy spacer and the seed/gen/f0/harm readout) renders on top of it
      // instead of below it.
      ImGui::SetCursorScreenPos(origin);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   void DrawMolderBody(GraphNode& gn, MolderNode* n)
   {
      char stat[192];
      if (!n->FileName().empty())
         snprintf(stat, sizeof(stat), "%s  -  %s", n->FileName().c_str(), n->Status().c_str());
      else
         snprintf(stat, sizeof(stat), "%s", n->Status().c_str());
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      if (ActionButton::Draw("Load...", ImVec2(tok::sampler_load_x, 0)))
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            n->LoadFile(path);
         }
      }
      FormParts::Inline();
      const bool recording = n->IsRecording();
      if (ActionButton::Draw(recording ? "Stop##molderRec" : "Record##molderRec", ImVec2(tok::sampler_stop_x, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         PushUndoCheckpoint();
         if (recording)
            n->StopRecording();
         else
            n->StartRecording();
      }

      FormParts::Inline();
      if (ActionButton::Draw("Roll", ImVec2(tok::sampler_roll_x, 0)))
      {
         PushUndoCheckpoint();
         n->Roll();
      }
      FormParts::Inline();
      if (ActionButton::Draw("Iterate", ImVec2(tok::sampler_stop_x, 0)))
      {
         PushUndoCheckpoint();
         n->Iterate();
      }
      FormParts::Inline();
      if (ActionButton::Draw("Reset##molder", ImVec2(tok::sampler_roll_x, 0)))
      {
         PushUndoCheckpoint();
         n->Reset();
      }

      Ui::Spacer(Ui::Space::S1);
      DrawMolderWaveform(n, 90.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S0_75);
      DrawMolderPartialBars(n, 36.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      // loop/reverse/ping-pong right-aligned on their own row, anchored off
      // the fixed declared content width rather than GetContentRegionAvail()
      // - see DrawSamplerBody's comment on why (it overlaps the node-editor
      // resize hit-zone otherwise).
      {
         const float toggleW = tok::sampler_toggle_w;
         const float modsW = toggleW * tok::sampler_mods_w_ratio + ImGui::GetStyle().ItemSpacing.x * tok::sampler_s_mods_w;
         const ImVec2 rowScreenPos = ImGui::GetCursorScreenPos();
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - modsW, rowScreenPos.y));
         bool loopBool = n->loop;
         if (AudioToggleButton("loop##molderLoop", &loopBool))
         {
            PushUndoCheckpoint();
            n->loop = loopBool;
         }
         FormParts::Inline();
         bool reverseBool = n->reverse;
         if (AudioToggleButton("rev##molderReverse", &reverseBool))
         {
            PushUndoCheckpoint();
            n->reverse = reverseBool;
         }
         FormParts::Inline();
         bool pingpongBool = n->pingpong;
         if (AudioToggleButton("p-p##molderPingpong", &pingpongBool))
         {
            PushUndoCheckpoint();
            n->pingpong = pingpongBool;
         }
      }
      Ui::Spacer(Ui::Space::S1);

      AudioSlider("chaos", &n->chaos, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("pitch", &n->pitch, params::Molder::pitch_lo, params::Molder::pitch_hi, "%.1f st", AudioHalfWidth());

      AudioSlider("tone", &n->tone, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("stretch", &n->stretch, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      AudioSlider("air", &n->air, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("snap", &n->snap, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      AudioSlider("time", &n->time, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("level", &n->level, params::Molder::level_lo, params::Molder::level_hi, "%.2f", AudioHalfWidth());

      if (AudioSlider("start", &n->start, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
         n->start = std::min(n->start, n->end - 0.01f);
      FormParts::Inline();
      if (AudioSlider("end", &n->end, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
         n->end = std::max(n->end, n->start + 0.01f);

      EndAudioBody();
   }


   // ----------------------------------------------------------- Grain Molder
   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawGrainMolderWaveform(GrainMolderNode* n, float h, float width)
   {
      const float w = width > 0.0f ? width : gAudioContentW;
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 br(origin.x + w, origin.y + h);
      const bool hasSample = n->waveformCacheCount > 0;

      ImGui::SetNextItemAllowOverlap();
      ImGui::SetCursorScreenPos(origin);
      UiInteract::Hit("##grainmolderwavebody", ImVec2(w, h));
      if (hasSample && (ImGui::IsItemActivated() || ImGui::IsItemActive()))
      {
         const float frac = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, 0.0f, 1.0f);
         const float target = std::clamp(frac, n->start, n->end);
         n->position = target;
         if (ImGui::IsItemActivated())
            n->TriggerPreview(target);
      }

      const bool isLight = IsThemeLight();
      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);

      const float midY = origin.y + h * 0.5f;
      AudioViz::MidLine(dl, origin.x, br.x, midY);

      if (hasSample)
      {
         const int count = n->waveformCacheCount;
         for (int i = 0; i < count; i++)
         {
            const float x = origin.x + w * (float)i / (float)count;
            const float barW = std::max(1.0f, w / (float)count);
            const float top = midY - n->waveformMax[i] * h * tok::sampler_top_ratio;
            const float bottom = midY - n->waveformMin[i] * h * tok::sampler_bottom_ratio;
            dl->AddRectFilled(ImVec2(x, top), ImVec2(x + barW, bottom),
                              isLight ? tok::Base(tok::col::accent_alt_deep, tok::sampler_fill_alpha_lg) : tok::Base(tok::col::accent_alt, tok::sampler_fill_alpha_lg));
         }

         const float startX = origin.x + w * std::clamp(n->start, 0.0f, 1.0f);
         const float endX = origin.x + w * std::clamp(n->end, 0.0f, 1.0f);
         const ImU32 dimCol = isLight ? tok::Base(tok::col::ink_white, tok::sampler_grain_molder_waveform_ink_white_alpha) : tok::Base(tok::col::ink_black, tok::sampler_grain_molder_waveform_ink_black_alpha);
         if (startX > origin.x)
            dl->AddRectFilled(origin, ImVec2(startX, br.y), dimCol);
         if (endX < br.x)
            dl->AddRectFilled(ImVec2(endX, origin.y), br, dimCol);

         // Primary yellow playhead: stays between start and end musically and UI-wise
         const auto& snap = n->VisualSnapshot();
         const float posClamped = std::clamp(n->position, n->start, n->end);
         const float activeFrac = (snap.selfActive && snap.selfPos >= 0.0f) ? snap.selfPos : posClamped;
         const float posX = origin.x + w * std::clamp(activeFrac, 0.0f, 1.0f);
         const ImU32 yellowCol = isLight ? tok::Base(tok::col::state_warn) : tok::Base(tok::col::role_modulation, tok::sampler_grain_molder_waveform_role_modulation_alpha);
         dl->AddLine(ImVec2(posX, origin.y), ImVec2(posX, br.y), yellowCol, tok::sampler_line_stroke_lg);

         // Polyphonic white playheads moving at different speeds according to incoming pitch
         for (int v = 0; v < snap.count; v++)
         {
            const auto& voice = snap.voices[v];
            if (voice.amp < 0.002f)
               continue;
            const float px = origin.x + w * std::clamp(voice.position, 0.0f, 1.0f);
            const int alpha = (int)(voice.amp * 255.0f);
            const ImU32 whiteCol = tok::U32(tok::sampler_white_col_shade, isLight, alpha);
            dl->AddLine(ImVec2(px, origin.y), ImVec2(px, br.y), whiteCol, tok::sampler_line_stroke_sm);
         }

         dl->AddLine(ImVec2(startX, origin.y), ImVec2(startX, br.y),
                     isLight ? tok::Base(tok::col::state_ok_deep_vivid) : tok::Base(tok::col::state_ok, tok::sampler_line_alpha_md), tok::sampler_line_stroke_lg);
         dl->AddLine(ImVec2(endX, origin.y), ImVec2(endX, br.y),
                     isLight ? tok::Base(tok::col::state_err) : tok::Base(tok::col::viz_pink, tok::sampler_line_alpha_md), tok::sampler_line_stroke_lg);
      }
      else
      {
         EmptyState::DrawCaption(origin, br, n->IsRendering() ? T("Molding...") : T("No sample loaded"));
      }
      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);

      if (hasSample)
      {
         const float handleW = tok::sampler_handle_w;
         const float startX = origin.x + w * std::clamp(n->start, 0.0f, 1.0f);
         const float endX = origin.x + w * std::clamp(n->end, 0.0f, 1.0f);

         const float grip = tok::sampler_grip;
         const float startGripX = std::clamp(startX, origin.x + grip * 0.5f, br.x - grip * 0.5f);
         const float endGripX = std::clamp(endX, origin.x + grip * 0.5f, br.x - grip * 0.5f);
         const ImU32 startCol = isLight ? tok::Base(tok::col::state_ok_deep_vivid) : tok::Base(tok::col::state_ok);
         const ImU32 endCol = isLight ? tok::Base(tok::col::state_err) : tok::Base(tok::col::viz_pink);
         dl->AddTriangleFilled(ImVec2(startGripX - grip * 0.5f, origin.y), ImVec2(startGripX + grip * 0.5f, origin.y), ImVec2(startGripX, origin.y + grip), startCol);
         dl->AddTriangleFilled(ImVec2(startGripX - grip * 0.5f, br.y), ImVec2(startGripX + grip * 0.5f, br.y), ImVec2(startGripX, br.y - grip), startCol);
         dl->AddTriangleFilled(ImVec2(endGripX - grip * 0.5f, origin.y), ImVec2(endGripX + grip * 0.5f, origin.y), ImVec2(endGripX, origin.y + grip), endCol);
         dl->AddTriangleFilled(ImVec2(endGripX - grip * 0.5f, br.y), ImVec2(endGripX + grip * 0.5f, br.y), ImVec2(endGripX, br.y - grip), endCol);

         const float startBtnX = std::clamp(startX - handleW * 0.5f, origin.x, br.x - handleW);
         const float endBtnX = std::clamp(endX - handleW * 0.5f, origin.x, br.x - handleW);

         ImGui::SetCursorScreenPos(ImVec2(startBtnX, origin.y));
         UiInteract::Hit("##gmstarthandle", ImVec2(handleW, h));
         if (ImGui::IsItemActivated())
            PushUndoCheckpoint();
         if (ImGui::IsItemActive())
            n->start = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, 0.0f, n->end - 0.01f);
         if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

         ImGui::SetCursorScreenPos(ImVec2(endBtnX, origin.y));
         UiInteract::Hit("##gmendhandle", ImVec2(handleW, h));
         if (ImGui::IsItemActivated())
            PushUndoCheckpoint();
         if (ImGui::IsItemActive())
            n->end = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, n->start + 0.01f, 1.0f);
         if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      }

      ImGui::SetCursorScreenPos(origin);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   void DrawGrainMolderBody(GraphNode& gn, GrainMolderNode* n)
   {
      char stat[192];
      if (!n->FileName().empty())
         snprintf(stat, sizeof(stat), "%s  -  %s", n->FileName().c_str(), n->Status().c_str());
      else
         snprintf(stat, sizeof(stat), "%s", n->Status().c_str());
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      if (ActionButton::Draw("Load...##grainMolder", ImVec2(tok::sampler_load_x, 0)))
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            n->LoadFile(path);
         }
      }
      FormParts::Inline();
      const bool recording = n->IsRecording();
      if (ActionButton::Draw(recording ? "Stop##gmRec" : "Record##gmRec", ImVec2(tok::sampler_stop_x, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         PushUndoCheckpoint();
         if (recording)
            n->StopRecording();
         else
            n->StartRecording();
      }

      FormParts::Inline();
      const bool playing = n->IsPlaying();
      if (ActionButton::Draw(playing ? "Stop##gmAud" : "Audition##gmAud", ImVec2(tok::sampler_load_x, 0), (playing) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         if (playing)
            n->StopPreview();
         else
            n->TriggerPreview(n->start);
      }

      // loop/rev/p-p toggles right-aligned on header row
      FormParts::Inline();
      const float toggleW = tok::sampler_toggle_w;
      const float modsW = toggleW * tok::sampler_mods_w_ratio + ImGui::GetStyle().ItemSpacing.x * tok::sampler_s_mods_w;
      const ImVec2 rowScreenPos = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - modsW, rowScreenPos.y));
      bool loopBool = n->loop;
      if (AudioToggleButton("loop##gmLoop", &loopBool))
      {
         PushUndoCheckpoint();
         n->loop = loopBool;
      }
      FormParts::Inline();
      bool reverseBool = n->reverse;
      if (AudioToggleButton("rev##gmReverse", &reverseBool))
      {
         PushUndoCheckpoint();
         n->reverse = reverseBool;
      }
      FormParts::Inline();
      bool pingpongBool = n->pingpong;
      if (AudioToggleButton("p-p##gmPingpong", &pingpongBool))
      {
         PushUndoCheckpoint();
         n->pingpong = pingpongBool;
      }

      // Read-only status word right-aligned
      {
         const bool noteConnected = n->noteInput.IsConnected();
         char status[32];
         if (noteConnected)
            snprintf(status, sizeof(status), "notes \xc2\xb7 %d", n->ActiveNoteCount());
         else if (n->IsAuditioning())
            snprintf(status, sizeof(status), "auditioning");
         else
            snprintf(status, sizeof(status), "%s",
                     Transport::Instance().IsPlaying() ? "auto \xc2\xb7 running" : "auto \xc2\xb7 press space");

         const ImVec2 textSize = ImGui::CalcTextSize(status);
         const ImVec2 rowPos = ImGui::GetCursorScreenPos();
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - textSize.x, rowPos.y));
         ImGui::TextColored(tok::RoleV4(tok::col::text_secondary), "%s", status);
      }

      Ui::Spacer(Ui::Space::S1_5);
      DrawGrainMolderWaveform(n, 130.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      // Row 1: grain | amount
      AudioSlider("grain", &n->grain, params::GrainMolder::grain_lo, params::GrainMolder::grain_hi, "%.0f ms", AudioHalfWidth(), LogTaper::PosToValue, LogTaper::ValueToPos);
      FormParts::Inline();
      AudioSlider("amount", &n->amount, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      // Row 2: key | order (or seed if random)
      {
         // AudioBareDropdown draws its own pin and spends the cell width on pin + field, same as a slider.
         const float halfTrackW = AudioHalfWidth();

         static const std::vector<std::string> kKeyNames = { "Level", "Bright", "Random" };
         AudioBareDropdown("gmKey", kKeyNames, n->key, [n](int i) {
            PushUndoCheckpoint();
            n->key = i;
         }, halfTrackW);
         FormParts::Inline();

         if (n->key == 2)
         {
            AudioSliderInt("seed", &n->seed, 1, 9999, AudioHalfWidth()); // see "unison" in DrawPaulStretchBody
         }
         else
         {
            static const std::vector<std::string> kOrderNames = { "Ascending", "Descending" };
            AudioBareDropdown("gmOrder", kOrderNames, n->descending ? 1 : 0, [n](int i) {
               PushUndoCheckpoint();
               n->descending = (i == 1);
            }, halfTrackW);
         }
      }

      // Row 3: start | end
      if (AudioSlider("start", &n->start, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->start = std::min(n->start, n->end - 0.01f);
         n->position = std::clamp(n->position, n->start, n->end);
      }
      FormParts::Inline();
      if (AudioSlider("end", &n->end, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->end = std::max(n->end, n->start + 0.01f);
         n->position = std::clamp(n->position, n->start, n->end);
      }

      // Row 4: position | level
      if (AudioSlider("position", &n->position, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
         n->position = std::clamp(n->position, n->start, n->end);
      FormParts::Inline();
      AudioSlider("level", &n->level, params::GrainMolder::level_lo, params::GrainMolder::level_hi, "%.2f", AudioHalfWidth());

      // Row 5: pitch | decay
      AudioSlider("pitch", &n->pitch, params::GrainMolder::pitch_lo, params::GrainMolder::pitch_hi, "%.1f st", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("decay", &n->decay, params::GrainMolder::decay_lo, params::GrainMolder::decay_hi, "%.2f s", AudioHalfWidth(), LogTaper::PosToValue, LogTaper::ValueToPos);

      EndAudioBody();
   }


   // Custom node body for Granular Synthesizer
   void DrawGranularBody(GraphNode& gn, GranularNode* n)
   {
      char stat[160];
      if (!n->FileName().empty())
         snprintf(stat, sizeof(stat), "%s  -  %s", n->FileName().c_str(), n->Status().c_str());
      else
         snprintf(stat, sizeof(stat), "%s", n->Status().c_str());
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      if (ActionButton::Draw("Load...", ImVec2(tok::sampler_load_x, 0)))
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            n->LoadFile(path);
         }
      }
      FormParts::Inline();
      const bool recording = n->IsRecording();
      if (ActionButton::Draw(recording ? "Stop##granRec" : "Record##granRec", ImVec2(tok::sampler_stop_x, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         PushUndoCheckpoint();
         if (recording)
            n->StopRecording();
         else
            n->StartRecording();
      }

      FormParts::Inline();
      bool freezeBool = n->freeze;
      if (AudioToggleButton("freeze##granFreeze", &freezeBool))
      {
         PushUndoCheckpoint();
         n->freeze = freezeBool;
      }

      FormParts::Inline();
      bool loopBool = n->loop;
      if (AudioToggleButton("loop##granLoop", &loopBool))
      {
         PushUndoCheckpoint();
         n->loop = loopBool;
      }

      Ui::Spacer(Ui::Space::S1);
      DrawGranularWaveform(n, 130.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1);

      // Row 1: Position & Scan
      if (AudioSlider("pos", &n->position, n->start, n->end, "%.3f", AudioHalfWidth()))
         n->Seek(n->position);   // the slider records the undo step itself
      FormParts::Inline();
      AudioSlider("scan", &n->scan, params::Granular::scan_lo, params::Granular::scan_hi, "%.2fx", AudioHalfWidth());

      // Row 2: Grain Size & Density
      AudioSlider("size", &n->grainLength, params::Granular::grain_length_lo, params::Granular::grain_length_hi, "%.0f ms", AudioHalfWidth(), LogTaper::PosToValue, LogTaper::ValueToPos);
      FormParts::Inline();
      AudioSlider("density", &n->density, params::Granular::density_lo, params::Granular::density_hi, "%.0f Hz", AudioHalfWidth(), LogTaper::PosToValue, LogTaper::ValueToPos);

      // Row 3: Random Position (Spray) & Random Length
      AudioSlider("spray", &n->randomPos, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("rnd size", &n->randomLength, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      // Row 4: Random Pitch & Pitch Shift
      AudioSlider("pitch", &n->pitchShift, params::Granular::pitch_shift_lo, params::Granular::pitch_shift_hi, "%.1f st", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("rnd pitch", &n->randomPitch, params::Granular::random_pitch_lo, params::Granular::random_pitch_hi, "%.1f st", AudioHalfWidth());

      // Row 5: Fine Tune & Reverse Probability
      AudioSlider("finetune", &n->fineTune, params::Granular::fine_tune_lo, params::Granular::fine_tune_hi, "%.0f c", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("reverse", &n->reverseProb, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      // Row 6: Window Envelope Shape & Pan Spread
      static const std::vector<std::string> sWinShapes = {
         "Hann", "Gaussian", "Triangle", "Exp Decay", "Trapezoid"
      };
      AudioBareDropdown("granShape", sWinShapes, n->windowShape,
                        [n](int idx) {
                           PushUndoCheckpoint();
                           n->windowShape = idx;
                        }, AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("pan spread", &n->randomPan, 0.0f, 1.0f, "%.2f", AudioHalfWidth());

      // Row 7: Master Pan & Width
      AudioSlider("pan", &n->pan, -1.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("width", &n->width, params::Granular::width_lo, params::Granular::width_hi, "%.2f", AudioHalfWidth());

      // Row 8: Dry/Wet Mix & Volume
      AudioSlider("mix", &n->mix, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("volume", &n->volume, params::Granular::volume_lo, params::Granular::volume_hi, "%.2f", AudioHalfWidth());

      // Row 9: Trim Start & End
      if (AudioSlider("start", &n->start, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->start = std::min(n->start, n->end - 0.01f);
         if (n->position < n->start)
            n->Seek(n->start);
      }
      FormParts::Inline();
      if (AudioSlider("end", &n->end, 0.0f, 1.0f, "%.3f", AudioHalfWidth()))
      {
         n->end = std::max(n->end, n->start + 0.01f);
         if (n->position > n->end)
            n->Seek(n->end);
      }

      EndAudioBody();
   }


   // One lane's waveform view: a drag-&-drop/click-to-load target when
   // empty, or the shared trimmed waveform (DrawTrimWave: start/end handles,
   // a cursor per sounding voice) once a sample is loaded.
   void DrawDrumLaneWaveform(DrumSequencerNode* n, int lane, float h)
   {
      float pos[DrumSequencerNode::kVoicesPerLane], amp[DrumSequencerNode::kVoicesPerLane];
      n->LaneCursors(lane, pos, amp);
      WaveCursor cursors[DrumSequencerNode::kVoicesPerLane];
      for (int v = 0; v < DrumSequencerNode::kVoicesPerLane; v++)
         cursors[v] = { pos[v], amp[v] };
      const TrimWaveInput in = DrawTrimWave("##drumlanewave", n->lanePeaks[lane], &n->laneStart[lane],
                                            &n->laneEnd[lane], gAudioContentW, h, cursors,
                                            DrumSequencerNode::kVoicesPerLane, -1.0f, T("No sample · drop or click"));
      if (n->lanePeaks[lane].Empty() && in.activated)
      {
         PushUndoCheckpoint();
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
            n->LoadFileToLane(lane, path);
      }
   }


   // One lane's card: waveform + clear/choke row + the five per-lane knobs.
   // Called once per lane inside each of the two BeginAudioColumn scopes in
   // DrawDrumSequencerBody, so gAudioBodyW/gAudioContentW already read as
   // the column's width - the section panel and knob row size themselves
   // from that with no extra plumbing (the "width is a scope" rule).
   void DrawDrumLaneCard(DrumSequencerNode* n, int lane)
   {
      ImGui::PushID(lane);
      // Cached for drag-drop lane resolution, covering the *whole* card
      // (header, buttons, waveform, sliders) rather than just the waveform
      // strip - a drop anywhere on the card should land on this lane, not
      // only inside the narrow black waveform box. GetCursorScreenPos()
      // here is canvas space, not real screen space - see the fields'
      // comment on DrumSequencerNode and DrumSequencerLaneForCanvasPos.
      const ImVec2 cardTop = ImGui::GetCursorScreenPos();
      n->laneCardCanvasX0[lane] = cardTop.x;
      n->laneCardCanvasY0[lane] = cardTop.y;
      n->laneCardCanvasX1[lane] = cardTop.x + gAudioContentW;
      char header[48];
      const std::string& fn = n->FileName(lane);
      if (fn.empty())
         snprintf(header, sizeof(header), "lane %d - %s", lane + 1, DrumPatterns::LaneRole(lane)); // role the groove library gives this lane
      else
      {
         std::string trimmed = fn.size() > tok::sampler_trimmed_limit ? fn.substr(0, 19) + "." : fn;
         snprintf(header, sizeof(header), "lane %d - %s", lane + 1, trimmed.c_str());
      }
      BeginAudioSection(header);

      {
         const float btnW = tok::sampler_btn_w;
         const float rowY = ImGui::GetCursorScreenPos().y;
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - btnW, rowY));
         const bool clearClicked = ActionButton::Draw("##clearlane", ImVec2(btnW, 0));
         {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 bmin = ImGui::GetItemRectMin();
            const ImVec2 bmax = ImGui::GetItemRectMax();
            const ImVec2 center((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
            const float iconSize = (bmax.y - bmin.y) * tok::sampler_icon_size_ratio;
            const ImU32 col = ImGui::IsItemHovered() ? tok::Role(tok::col::state_err) : ImGui::GetColorU32(ImGuiCol_TextDisabled);
            glyph::DrawX(dl, center, iconSize, col);
         }
         if (clearClicked)
         {
            PushUndoCheckpoint();
            n->ClearLane(lane);
         }
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX, rowY));
         char chokeLabel[16];
         snprintf(chokeLabel, sizeof(chokeLabel), n->laneChoke[lane] == 0 ? "off" : "%d", n->laneChoke[lane]);
         if (NodeDropdownField(chokeLabel, ImVec2(tok::sampler_drum_lane_card_node_dropdown_field_x, 0), "choke"))
         {
            PushUndoCheckpoint();
            n->laneChoke[lane] = (n->laneChoke[lane] + 1) % tok::sampler_lane_choke;
         }
         Ui::Claim(ImVec2(gAudioContentW, ImGui::GetFrameHeight()));
      }

      DrawDrumLaneWaveform(n, lane, 84.0f);
      Ui::Spacer(Ui::Space::S0_75);

      // Horizontal sliders, two per row, rather than a knob row - each is
      // shorter than a knob-plus-caption, and the height that frees up goes
      // to the waveform above instead (same two-per-row rhythm Sampler's
      // body uses). pitch pairs with fine tune (mirrors Sampler's own
      // pitch/finetune pair) rather than leaving pan alone on an odd row.
      {
         const float half = AudioHalfWidth();
         AudioSlider("transient", &n->laneTransient[lane], -1.0f, 1.0f, "%.2f", half);
         FormParts::Inline();
         AudioSlider("decay", &n->laneDecay[lane], 0.0f, 1.0f, "%.2f", half);
         AudioSlider("pitch", &n->lanePitch[lane], params::DrumSequencer::lane_pitch_lo, params::DrumSequencer::lane_pitch_hi, "%.1f st", half);
         FormParts::Inline();
         AudioSlider("fine tune", &n->laneFineTune[lane], params::DrumSequencer::lane_fine_tune_lo, params::DrumSequencer::lane_fine_tune_hi, "%.0f c", half);
         AudioSlider("volume", &n->laneVolume[lane], 0.0f, 1.0f, "%.2f", half);
         FormParts::Inline();
         AudioSlider("pan", &n->lanePan[lane], -1.0f, 1.0f, "%.2f", half);
         // Fourth row: the accent pair (pitch + level on full-velocity steps
         // only, for two-tone bells). Explicit param indices 300 + lane and
         // 310 + lane keep both out of the gParamCounter sequence, so the six
         // sliders above (and every saved modulation binding on them) keep
         // their ordinals; 300..317 sit between the float ordinals (< ~60)
         // and kDiscreteParamBase (400).
         char accentName[40], levelName[40];
         snprintf(accentName, sizeof(accentName), "lane %d accent", lane + 1);
         snprintf(levelName, sizeof(levelName), "lane %d accent vol", lane + 1);
         AudioSlider("accent", &n->laneAccentPitch[lane], params::DrumSequencer::lane_accent_pitch_lo, params::DrumSequencer::lane_accent_pitch_hi, "%+.1f st", half, nullptr,
                     nullptr, 300 + lane, accentName);   // ui-audit-ok: index (modulation param id base for the lane)
         FormParts::Inline();
         AudioSlider("accent vol", &n->laneAccentLevel[lane], params::DrumSequencer::lane_accent_level_lo, params::DrumSequencer::lane_accent_level_hi, "%+.1f dB", half, nullptr,
                     nullptr, 310 + lane, levelName);   // ui-audit-ok: index (modulation param id base for the lane)
      }

      EndAudioSection();
      n->laneCardCanvasY1[lane] = ImGui::GetCursorScreenPos().y;
      ImGui::PopID();
   }


   // ---- groove picker (library in nodes/DrumPatterns.h) -------------------
   // All 141 grooves as one flat list with a parallel category column, so the
   // existing dropdown popup shows category headers and its filter box.
   struct DrumGrooveLists
   {
      std::vector<std::string> names;
      std::vector<std::string> cats; // per groove, for gDropdown.categories
      std::vector<std::string> catNames;
      std::vector<int> catFirst; // first groove index of each category
      int count = 0;
      DrumGrooveLists()
      {
         const DrumPatterns::Groove* g = DrumPatterns::All(count);
         int nc = 0;
         const char* const* cn = DrumPatterns::Categories(nc);
         for (int c = 0; c < nc; c++)
         {
            catNames.push_back(cn[c]);
            catFirst.push_back(-1);
         }
         for (int i = 0; i < count; i++)
         {
            names.push_back(g[i].name);
            cats.push_back(g[i].category);
            for (int c = 0; c < nc; c++)
               if (catNames[(size_t)c] == g[i].category && catFirst[(size_t)c] < 0)
                  catFirst[(size_t)c] = i;
         }
      }
      int IndexOfName(const std::string& name) const
      {
         for (int i = 0; i < count; i++)
            if (names[(size_t)i] == name)
               return i;
         return -1;
      }
      int IndexOfCategory(const std::string& cat) const
      {
         for (size_t c = 0; c < catNames.size(); c++)
            if (catNames[c] == cat)
               return (int)c;
         return -1;
      }
   };

   const DrumGrooveLists& DrumGrooves()
   {
      static const DrumGrooveLists lists;
      return lists;
   }


   // One undo step for the whole pick (pattern, rate, swing, steps, accents,
   // kit fill). Inside a dropdown pick the checkpoint is already taken and this
   // one is suppressed, so it never doubles.
   void ApplyDrumGroove(DrumSequencerNode* n, int grooveIdx, int part)
   {
      int count = 0;
      const DrumPatterns::Groove* all = DrumPatterns::All(count);
      if (grooveIdx < 0 || grooveIdx >= count)
         return;
      PushUndoCheckpoint();
      n->ApplyPattern(all[grooveIdx], std::clamp(part, 0, 2));
   }


   // "My grooves": .mid files the user keeps in <app support>/grooves, listed
   // after the library in the groove picker. Read when the picker opens (not
   // every frame), sorted by name.
   static const char* const kMyGroovesCategory = "My grooves";
   std::string DrumGrooveDir() { return AppPaths::AppSupportDir() + "/grooves"; }
   std::vector<std::string> ScanDrumGrooveFiles()
   {
      std::vector<std::string> out;
      std::error_code ec;
      const auto dir = AppPaths::FsPath(DrumGrooveDir());
      for (auto it = std::filesystem::directory_iterator(dir, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec))
      {
         if (!it->is_regular_file(ec))
            continue;
         std::string ext = it->path().extension().u8string();
         std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
         if (ext == ".mid" || ext == ".midi")
            out.push_back(it->path().u8string());
      }
      std::sort(out.begin(), out.end());
      return out;
   }
   std::string DrumGrooveStem(const std::string& path)
   {
      std::string name = path.substr(path.find_last_of("/\\") == std::string::npos ? 0 : path.find_last_of("/\\") + 1);
      const size_t dot = name.find_last_of('.');
      return (dot != std::string::npos && dot > 0) ? name.substr(0, dot) : name;
   }
   void ApplyDrumGrooveFile(DrumSequencerNode* n, const std::string& path)
   {
      PushUndoCheckpoint();
      std::string err;
      if (!n->ApplyMidiFile(path, err))
         Notices::Post(Notices::Level::Warning, "drum.midi", "Could not read that MIDI file", err);
   }
   void RevealDrumGrooveDir()
   {
      AppPaths::EnsureDir(DrumGrooveDir());
      Platform::RevealInFileManager(DrumGrooveDir());
   }


   // Picker dropdown. Deliberately NOT AudioBareDropdown: that registers the
   // button as a modulatable enum param, and a cable on it would re-apply a
   // whole groove (and push an undo step) on every change of the driven value.
   // This opens the shared popup directly and never registers a param.
   void DrumPickerDropdown(const char* id, const char* caption, const std::vector<std::string>& options,
                           const std::vector<std::string>& categories, int current, float width,
                           std::function<void(int)> onSelect, bool focusSearch)
   {
      const std::string label = std::string(caption) + "##" + id;
      if (NodeDropdownField(label.c_str(), ImVec2(width, 0)))
      {
         gDropdown.options = options;
         gDropdown.categories = categories;
         gDropdown.onSelect = std::move(onSelect);
         gDropdown.current = current;
         gDropdown.justOpened = true;
         gDropdown.focusSearch = focusSearch;
         gDropdown.filterBuf[0] = '\0';
      }
   }


   // Compact segmented pill: equal cells, 1px apart, frame-height tall (the same
   // height as every other strip button). Cell width fits the widest label with
   // the bundled font at the current UI scale, never below minW. Returns the
   // clicked cell or -1. markCell draws the playhead dot on that cell.
   float DrumPillCellW(const char* const* labels, int count, float minW)
   {
      float w = minW;
      for (int i = 0; i < count; i++)
         w = std::max(w, ImGui::CalcTextSize(labels[i]).x + ImGui::GetStyle().FramePadding.x * tok::sampler_drum_pill_cell_w_ratio + tok::space_1);
      return std::ceil(w);
   }


   int DrumSegmentedPill(const char* id, const char* const* labels, int count, int selected, float cellW, int markCell = -1)
   {
      int clicked = -1;
      for (int i = 0; i < count; i++)
      {
         if (i > 0)
            FormParts::Inline(0.0f, 1.0f);
         bool on = (selected == i);
         char lbl[48];
         snprintf(lbl, sizeof(lbl), "%s##%s%d", labels[i], id, i);
         if (AudioToggleButton(lbl, &on, cellW))
            clicked = i;
         if (i == markCell)
         {
            const ImVec2 bmin = ImGui::GetItemRectMin();
            const ImVec2 bmax = ImGui::GetItemRectMax();
            Surface::Dot(ImGui::GetWindowDrawList(), ImVec2(bmax.x - tok::space_1_25, bmin.y + tok::space_1_25), tok::sampler_drum_segmented_pill_r,
                                                        tok::Role(tok::col::role_modulation));
         }
      }
      return clicked;
   }


   namespace
   {
      using DrumSequencerBodyRow = params::Row<DrumSequencerNode>;
      const DrumSequencerBodyRow kDrumSequencerBodyRows1[] = {
         DrumSequencerBodyRow::KnobInt<&DrumSequencerNode::numSteps>("steps", 1, DrumSequencerNode::kMaxSteps),
         DrumSequencerBodyRow::Knob<&DrumSequencerNode::swing>("swing", 0.0f, 1.0f).Fmt("%.2f"),
         DrumSequencerBodyRow::Knob<&DrumSequencerNode::volume>("output", 0.0f, 1.0f).Fmt("%.2f"),
      };
      const DrumSequencerBodyRow kDrumSequencerBodyRows2[] = {
         DrumSequencerBodyRow::Knob<&DrumSequencerNode::globalTransient>("transient", -1.0f, 1.0f).Fmt("%.2f"),
         DrumSequencerBodyRow::Knob<&DrumSequencerNode::globalDecay>("decay", -1.0f, 1.0f).Fmt("%.2f"),
         DrumSequencerBodyRow::Knob<&DrumSequencerNode::globalPitch>("pitch", params::DrumSequencer::global_pitch_lo, params::DrumSequencer::global_pitch_hi).Fmt("%.1f st"),
         DrumSequencerBodyRow::Knob<&DrumSequencerNode::globalPan>("pan", -1.0f, 1.0f).Fmt("%.2f"),
      };
   }

   void DrawDrumSequencerBody(GraphNode& gn, DrumSequencerNode* n)
   {
      const DrumGrooveLists& gl = DrumGrooves();
      const int grooveIdx = gl.IndexOfName(n->patternName);
      char grooveLabel[96];
      // A pattern from a MIDI file (dropped, or from My grooves) keeps the file's name.
      const bool fromFile = grooveIdx < 0 && !n->patternName.empty();
      if (grooveIdx >= 0)
         snprintf(grooveLabel, sizeof(grooveLabel), "%s - %c", n->patternName.c_str(), 'A' + std::clamp(n->patternPart, 0, 2));
      else if (fromFile)
         snprintf(grooveLabel, sizeof(grooveLabel), "%s", n->patternName.c_str());
      else
         snprintf(grooveLabel, sizeof(grooveLabel), "custom pattern");
      char stat[160];
      if (n->run)
         snprintf(stat, sizeof(stat), "%s - %s steps - %s - %d loaded", grooveLabel, UiFmt::Count((long long)(std::clamp(n->numSteps, 1, DrumSequencerNode::kMaxSteps))).c,
                  MusicTime::RateDivisionName(n->rate), n->LoadedLaneCount());
      else
         snprintf(stat, sizeof(stat), "stopped - %s - %s steps - %s", grooveLabel, UiFmt::Count((long long)(std::clamp(n->numSteps, 1, DrumSequencerNode::kMaxSteps))).c,
                  MusicTime::RateDivisionName(n->rate));

      BeginAudioBody(gn.index, gn.category, kAudioWideWidth, stat);

      // ---- lane cards: 4 rows x 2 columns, left column lanes 1-4, right
      // column lanes 5-8, matching the mockup. BeginAudioColumns is the
      // §1k mechanism for a node wider than kAudioNodeWidth - unlike
      // Wavetable's A/B engines, both columns here are the *same* kind of
      // content (four stacked lane cards each), not two parallel modes.
      {
         BeginAudioColumns(2);
         BeginAudioColumn(0);
         for (int lane = 0; lane < 4; lane++)
         {
            DrawDrumLaneCard(n, lane);
            Ui::Spacer(Ui::Space::S1);
         }
         EndAudioColumn();
         BeginAudioColumn(1);
         for (int lane = 4; lane < DrumSequencerNode::kNumLanes; lane++)
         {
            DrawDrumLaneCard(n, lane);
            Ui::Spacer(Ui::Space::S1);
         }
         EndAudioColumn();
         EndAudioColumns();
      }
      Ui::Spacer(Ui::Space::S0_5);

      // ---- groove picker: ONE row. category | groove | < > | A B C pill.
      // The dropdowns share the remaining width, the nav buttons and the part
      // pill cells share one cell width, so the row spans the node edge to
      // edge. Applying a groove replaces the pattern, rate, swing and step
      // count and fills empty lanes from the bundled kit (one undo step).
      {
         const float gap = ImGui::GetStyle().ItemSpacing.x;
         static const char* const kParts[3] = { "A", "B", "C" };
         const float pcw = DrumPillCellW(kParts, 3, 24.0f);
         const float pillW = pcw * tok::sampler_pill_w_ratio + tok::space_0_5;
         const float navW = pcw;
         const float dropW = AudioFullWidth() - pillW - navW * tok::sampler_drop_w_ratio - gap * tok::sampler_a_drop_w;
         const float catW = std::floor(dropW * tok::sampler_drum_sequencer_body_ratio);
         const float grvW = dropW - catW;
         const int curCat = grooveIdx >= 0 ? gl.IndexOfCategory(gl.cats[(size_t)grooveIdx]) : -1;
         const int part = std::clamp(n->patternPart, 0, 2);

         // The library's categories plus "My grooves" (picks the first file there, or shows the folder when empty).
         static const std::vector<std::string> catOptions = [&gl]() {
            std::vector<std::string> v = gl.catNames;
            v.push_back(kMyGroovesCategory);
            return v;
         }();
         const char* catCaption = curCat >= 0 ? gl.catNames[(size_t)curCat].c_str() : (fromFile ? kMyGroovesCategory : "category");
         DrumPickerDropdown("drumcat", catCaption, catOptions, {}, curCat >= 0 ? curCat : (fromFile ? (int)gl.catNames.size() : -1),
                            catW,
                            [n, part](int c) {
                               const DrumGrooveLists& l = DrumGrooves();
                               if (c >= 0 && c < (int)l.catFirst.size() && l.catFirst[(size_t)c] >= 0)
                                  ApplyDrumGroove(n, l.catFirst[(size_t)c], part);
                               else if (c == (int)l.catNames.size())
                               {
                                  const std::vector<std::string> files = ScanDrumGrooveFiles();
                                  if (files.empty())
                                     RevealDrumGrooveDir();
                                  else
                                     ApplyDrumGrooveFile(n, files[0]);
                               }
                            },
                            /*focusSearch=*/false);
         FormParts::Inline();
         // Built at the click, not every frame: the library, then each file in the grooves folder, then a last
         // "open folder" row so the folder can be found (it lives in the app's support directory).
         const std::string grvLabel = std::string(grooveIdx >= 0 ? gl.names[(size_t)grooveIdx].c_str()
                                                                 : (fromFile ? n->patternName.c_str() : "pick a groove")) + "##drumgroove";
         if (NodeDropdownField(grvLabel.c_str(), ImVec2(grvW, 0)))
         {
            const std::vector<std::string> files = ScanDrumGrooveFiles();
            gDropdown.options = gl.names;
            gDropdown.categories = gl.cats;
            int current = grooveIdx;
            for (size_t f = 0; f < files.size(); f++)
            {
               gDropdown.options.push_back(DrumGrooveStem(files[f]));
               gDropdown.categories.push_back(kMyGroovesCategory);
               if (fromFile && current < 0 && DrumGrooveStem(files[f]) == n->patternName)
                  current = gl.count + (int)f;
            }
            gDropdown.options.push_back(files.empty() ? "Add .mid files: open the grooves folder" : "Open the grooves folder");
            gDropdown.categories.push_back(kMyGroovesCategory);
            gDropdown.onSelect = [n, part, files](int i) {
               const DrumGrooveLists& l = DrumGrooves();
               if (i >= 0 && i < l.count)
                  ApplyDrumGroove(n, i, part);
               else if (i >= l.count && i < l.count + (int)files.size())
                  ApplyDrumGrooveFile(n, files[(size_t)(i - l.count)]);
               else if (i == l.count + (int)files.size())
                  RevealDrumGrooveDir();
            };
            gDropdown.current = current;
            gDropdown.justOpened = true;
            gDropdown.focusSearch = true;
            gDropdown.filterBuf[0] = '\0';
         }
         FormParts::Inline();
         const bool prev = ActionButton::Draw("<##drumgrvprev", ImVec2(navW, 0));
         FormParts::Inline();
         const bool next = ActionButton::Draw(">##drumgrvnext", ImVec2(navW, 0));
         if ((prev || next) && gl.count > 0)
         {
            const int target = grooveIdx < 0 ? (next ? 0 : gl.count - 1)
                                             : (grooveIdx + (next ? 1 : gl.count - 1)) % gl.count;
            ApplyDrumGroove(n, target, part);
         }
         FormParts::Inline();
         // Parts: greyed out until a groove has been picked (nothing to switch).
         if (grooveIdx < 0)
            Ui::BeginDisabled();
         const int pc = DrumSegmentedPill("drumpart", kParts, 3, grooveIdx >= 0 ? part : -1, pcw);
         if (pc >= 0 && grooveIdx >= 0)
            ApplyDrumGroove(n, grooveIdx, pc);
         if (grooveIdx < 0)
            Ui::EndDisabled();
      }
      Ui::Spacer(Ui::Space::S0_5);

      // ---- step grid: the visualizer, and the primary editable control ----
      {
         const int steps = std::clamp(n->numSteps, 1, DrumSequencerNode::kMaxSteps);
         // Paging: columns per page = min(steps, 16); cell width is fixed by
         // that so the grid doesn't change shape between pages. A short last
         // page (e.g. steps 17-20) draws only its real steps.
         const int pageSteps = DrumSequencerNode::kEditPageSteps;
         const int gridCols = std::min(steps, pageSteps);
         const int page = std::clamp(n->editPage, 0, (steps - 1) / pageSteps);
         const int pageFirst = page * pageSteps;
         const int pageCols = std::min(gridCols, steps - pageFirst);
         const float toggleW = tok::sampler_drum_sequencer_toggle_w; // the small button's own padding makes it wider than 20, which put S under the first step cell
         const float gutterW = toggleW * tok::sampler_gutter_w_ratio + tok::sampler_drum_sequencer_gutter_w * tok::sampler_drum_sequencer_gutter_w + tok::space_1_5; // R | M | S (82px)
         const float rightGutterW = tok::sampler_right_gutter_w; // Output pin gutter on the right
         const float rowH = tok::sampler_row_h;
         const float rowGap = tok::space_0_5;
         const float cellGap = 1.0f;
         const float stepsW = gAudioBodyW - gutterW - rightGutterW;
         const float cellW = (stepsW - cellGap * (float)(gridCols - 1)) / (float)gridCols;
         const ImVec2 origin = ImGui::GetCursorScreenPos();
         n->gridCanvasTopY = origin.y;
         n->gridCanvasRowH = rowH + rowGap;
         ImDrawList* dl = ImGui::GetWindowDrawList();
         const bool isLight = IsThemeLight();
         const int curStep = n->run ? n->CurrentStep() : -1; // no playhead while stopped
         const double beatsPerBar = Transport::Instance().BeatsPerBar();
         const double beatsPerStep = std::max(1e-6, MusicTime::BeatsFor((MusicTime::RateDivision)n->rate));
         const int stepsPerBar = std::max(1, (int)std::lround(beatsPerBar / beatsPerStep));

         for (int lane = 0; lane < DrumSequencerNode::kNumLanes; lane++)
         {
            const float y0 = origin.y + (float)lane * (rowH + rowGap);
            ImGui::PushID(lane);

            // ---- gutter: randomise, mute, solo ------------------------
            ImGui::SetCursorScreenPos(ImVec2(origin.x, y0));
            if (AudioSmallButton("R##randlane", toggleW, rowH))
            {
               PushUndoCheckpoint();
               n->RandomizeLane(lane);
            }
            FormParts::Inline(0.0f, tok::sampler_drum_sequencer_body_inline_layout);
            bool muteBool = n->laneMute[lane];
            if (AudioMuteButton("M##mute", &muteBool, toggleW, rowH))
            {
               PushUndoCheckpoint();
               n->laneMute[lane] = muteBool;
            }
            FormParts::Inline(0.0f, tok::sampler_drum_sequencer_body_inline_layout);
            bool soloBool = n->laneSolo[lane];
            if (AudioSoloButton("S##solo", &soloBool, toggleW, rowH))
            {
               PushUndoCheckpoint();
               n->laneSolo[lane] = soloBool;
            }

            // ---- steps -----------------------------------------------------
            for (int sc = 0; sc < pageCols; sc++)
            {
               const int s = pageFirst + sc; // absolute step index
               const float x0 = origin.x + gutterW + (float)sc * (cellW + cellGap);
               ImGui::PushID(s);
               ImGui::SetCursorScreenPos(ImVec2(x0, y0));
               UiInteract::Hit("cell", ImVec2(cellW, rowH));
               float& vel = n->stepVel[lane][s];

               if (ImGui::IsItemActivated())
               {
                  PushUndoCheckpoint();
                  const bool wasOn = vel > 0.0f;
                  vel = wasOn ? 0.0f : 0.8f;
                  gDrumGridDrag.active = true;
                  gDrumGridDrag.paintOn = !wasOn;
                  gDrumGridDrag.originLane = lane;
                  gDrumGridDrag.originStep = s;
               }
               const bool isOrigin = (gDrumGridDrag.originLane == lane && gDrumGridDrag.originStep == s);
               if (isOrigin && ImGui::IsItemActive() && vel > 0.0f &&
                   ImGui::IsMouseDragging(ImGuiMouseButton_Left, tok::drag_threshold_fine))
               {
                  const float my = ImGui::GetIO().MousePos.y;
                  const float t = 1.0f - std::clamp((my - y0) / rowH, 0.0f, 1.0f);
                  vel = std::clamp(0.05f + t * 0.95f, 0.05f, 1.0f);
                  char buf[32];
                  snprintf(buf, sizeof(buf), "%s", UiFmt::F2(vel).c);
                  SetAudioReadout("velocity", buf);
               }
               else if (gDrumGridDrag.active && !isOrigin && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
               {
                  vel = gDrumGridDrag.paintOn ? 0.8f : 0.0f;
               }

               const bool isBar = (s % stepsPerBar) == 0;
               // The shared step recess and playhead edge; the velocity bar fills it from below, and a bar start
               // carries a hairline on its left edge so the grid still reads in bars.
               const ImVec2 cMin(x0, y0), cMax(x0 + cellW - cellGap, y0 + rowH);
               StepCell::Draw(dl, cMin, cMax, false, false, ImGui::IsItemHovered());
               if (vel > 0.0f)
               {
                  const float fillTop = y0 + (1.0f - vel) * rowH;
                  const ImU32 fillCol = (s == curStep && n->run) ? (isLight ? tok::Base(tok::col::text_warn) : tok::Base(tok::col::role_modulation))
                                                                 : (isLight ? tok::Base(tok::col::accent, tok::sampler_drum_sequencer_body_accent_alpha) : tok::Base(tok::col::accent_pale_muted_warm, tok::sampler_drum_sequencer_body_accent_pale_muted_warm_alpha));
                  // ui-content-begin: instrument picture: the step pattern
                  dl->AddRectFilled(ImVec2(x0 + 1.0f, fillTop), ImVec2(cMax.x - 1.0f, y0 + rowH - 1.0f), fillCol, tok::radius_cell);
                  // ui-content-end
               }
               if (isBar && s > 0)
                  // ui-content-begin: instrument picture: the step pattern
                  dl->AddLine(ImVec2(x0 - cellGap * 0.5f, y0), ImVec2(x0 - cellGap * 0.5f, y0 + rowH),
                              isLight ? tok::Base(tok::col::edge_mid_light_fixed) : tok::Base(tok::col::edge_lo_light), tok::sampler_drum_sequencer_body_stroke);
                  // ui-content-end
               if (s == curStep)
                  StepCell::PlayheadOutline(dl, cMin, cMax);

               ImGui::PopID();
            }

            // ---- lane output pin: right gutter ----------------------------
            const float pinX = origin.x + gutterW + stepsW + rightGutterW * 0.5f;
            const float pinY = y0 + rowH * 0.5f;
            const int pinId = gn.OutputPinId(1 + lane);

            ed::BeginPin(pinId, ed::PinKind::Output);
            ed::PinPivotAlignment(ImVec2(tok::sampler_drum_sequencer_body_pin_pivot_alignment_x, tok::sampler_drum_sequencer_body_pin_pivot_alignment_y));
            const ImVec2 pinCenter(pinX, pinY);
            const ImVec2 pinMin(pinCenter.x - kPinHit * 0.5f, pinCenter.y - kPinHit * 0.5f);
            const ImVec2 pinMax(pinCenter.x + kPinHit * 0.5f, pinCenter.y + kPinHit * 0.5f);
            ed::PinRect(pinMin, pinMax);

            PinDot::Cable(dl, pinCenter, /*prediction=*/false, isLight);
            ed::EndPin();

            ImGui::PopID();
         }
         if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            gDrumGridDrag.active = false;

         ImGui::SetCursorScreenPos(
            ImVec2(origin.x, origin.y + (float)DrumSequencerNode::kNumLanes * (rowH + rowGap) + tok::space_1));
         Ui::Claim(ImVec2(gAudioBodyW, tok::sampler_drum_sequencer_spacer_h_sm));

         // ---- grid stat line: left readout, compact '1-16 | 17-32' pill
         // right-aligned. Always drawn (greyed via BeginDisabled at <= 16
         // steps) so the node never changes height; same frame height as the
         // other strip buttons. The dot marks the page the playhead is on.
         {
            static const char* const kPages[2] = { "1-16", "17-32" };
            const float pgw = DrumPillCellW(kPages, 2, 24.0f);
            const float pillW = pgw * tok::sampler_drum_sequencer_pill_w + 1.0f;
            const bool paged = steps > pageSteps;
            const int playPage = (n->run && paged) ? curStep / pageSteps : -1;
            const float startX = ImGui::GetCursorPosX();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s steps - %s", UiFmt::Count((long long)(steps)).c, MusicTime::RateDivisionName(n->rate));
            FormParts::Inline();
            Ui::ColumnAt(startX + AudioFullWidth() - pillW);
            if (!paged)
               Ui::BeginDisabled();
            const int pc = DrumSegmentedPill("drumpage", kPages, 2, page, pgw, playPage);
            if (pc >= 0)
               n->editPage = pc;
            if (!paged)
               Ui::EndDisabled();
         }
      }
      Ui::Spacer(Ui::Space::S0_5);

      // ---- global controls: rate + 3 pattern knobs on top, then the four
      // offset knobs that compose on top of every lane's own value
      // (DrumSequencerNode's class comment / PushDirtyParams) below -
      // symmetric 4-and-4 so neither row reads as an afterthought tacked
      // onto the other. "output" here is the node's own post-mix level;
      // there is no second "volume" knob in the offsets row below - a
      // per-lane multiplicative volume offset duplicated what this one
      // already does, so it was folded away rather than kept as a
      // confusable second control with the same effect.
      {
         AudioKnobRow row(tok::sampler_drum_sequencer_body_audio_knob_row_layout);
         row.Dropdown("rate", MusicTime::RateDivisionList(), n->rate,
                      [n](int i) { PushUndoCheckpoint(); n->rate = i; });
         Ui::DrawKnobs(row, n, kDrumSequencerBodyRows1);
         row.End();
      }
      {
         AudioKnobRow row(tok::sampler_drum_sequencer_body_audio_knob_row_layout);
         Ui::DrawKnobs(row, n, kDrumSequencerBodyRows2);
         row.End();
      }
      Ui::Spacer(Ui::Space::S0_5);
      {
         const float gap = ImGui::GetStyle().ItemSpacing.x;
         const float btnW = (AudioFullWidth() - gap * tok::sampler_stop_btn_w) / tok::sampler_btn_w_ratio;
         AudioToggleButton(n->run ? "Stop##drumrun" : "Run##drumrun", &n->run, btnW);
         FormParts::Inline();
         if (ActionButton::Draw("Randomise", ImVec2(btnW, 0)))
         {
            PushUndoCheckpoint();
            n->Randomize();
         }
         FormParts::Inline();
         if (ActionButton::Draw("Clear", ImVec2(btnW, 0)))
         {
            PushUndoCheckpoint();
            n->ClearPattern();
         }
      }

      EndAudioBody();
   }


   // ---- Looper -----------------------------------------------------------
   // Status line: what the looper is doing right now and what a press will do.
   // Rate drift rule: at any playback rate other than exactly 1.0x the loop
   // plays in length / |rate| and drifts against the transport; overdub pauses.
   void LooperStatusText(LooperNode* n, char* out, size_t cap)
   {
      const Transport& tr = Transport::Instance();
      const double bpm = std::max(1.0f, tr.Tempo());
      const double bar = std::max(1e-6, tr.BeatsPerBar());
      const std::vector<std::string>& divs = MusicTime::RateDivisionList();
      const char* takeName = (n->take > 0 && n->take - 1 < (int)divs.size()) ? divs[(size_t)(n->take - 1)].c_str() : "free";
      char len[48];
      const double bars = (double)n->LengthSeconds() * bpm / 60.0 / bar;
      if (std::fabs(bars - std::round(bars)) < 0.02 && bars >= 0.98)
         snprintf(len, sizeof(len), "%d bar%s", (int)std::lround(bars), std::lround(bars) == 1 ? "" : "s");
      else
         snprintf(len, sizeof(len), "%s bars", UiFmt::F2(bars).c);
      const bool unity = n->AtUnity();
      char drift[64] = "";
      if (!unity)
         snprintf(drift, sizeof(drift), " - %s, drifts off the grid", UiFmt::Ratio(std::fabs(n->Rate())).c);
      switch (n->CurrentState())
      {
         case LooperNode::kArmed:
         {
            double grid = bar;
            if (n->take > 0)
               grid = std::min(bar, MusicTime::BeatsFor((MusicTime::RateDivision)std::clamp(n->take - 1, 0, MusicTime::kNumRateDivisions - 1)));
            const double into = std::fmod(tr.Beats(), grid);
            snprintf(out, cap, "armed - starts in %s", UiFmt::Beats(grid - into).c);
            break;
         }
         case LooperNode::kRecording:
            if (n->TargetSeconds() > 0.0f)
               snprintf(out, cap, "recording - %s / %s (%s)", UiFmt::Sec(n->LengthSeconds()).c, UiFmt::Sec(n->TargetSeconds()).c, takeName);
            else
               snprintf(out, cap, "recording - %s - Rec ends it", UiFmt::Sec(n->LengthSeconds()).c);
            break;
         case LooperNode::kPlaying:
            snprintf(out, cap, "playing - %s - %s - comp %s%s", len, UiFmt::Sec(n->LengthSeconds()).c, UiFmt::Ms(n->CompensationMs()).c, drift);
            break;
         case LooperNode::kOverdubbing:
            snprintf(out, cap, "overdubbing - %s - %s", len, UiFmt::Sec(n->LengthSeconds()).c);
            break;
         case LooperNode::kStopped:
            snprintf(out, cap, "stopped - %s - Play resumes%s", len, drift);
            break;
         default:
            if (n->take > 0)
               snprintf(out, cap, "empty - Rec records %s (%s)", takeName, n->syncStart ? "on the grid" : "now");
            else
               snprintf(out, cap, "empty - Rec starts, Rec again ends the take");
            break;
      }
      if (n->CurrentState() == LooperNode::kOverdubbing && !unity)
      {
         // Overdub only writes at the recorded rate.
         const size_t used = strlen(out);
         if (used + 1 < cap)
            snprintf(out + used, cap - used, " (paused off 1.00x)");
      }
      // A loop file that would not write or read: say so instead of the state line.
      if (!n->LoopStatus().empty())
         snprintf(out, cap, "%s", n->LoopStatus().c_str());
   }


   // Loop waveform, drawn like the Sampler's (same 140 px box, same columns,
   // colours, playhead and border) with the Looper's extras: beat and bar ticks
   // when the loop is a whole number of beats, and the recorded extent against
   // the take window while a fixed take records. No start/end triangles: the
   // Looper has no start/end.
   // ui-content-begin: node visualizer: the signal picture (trace, spectrum, meter, grid)
   void DrawLooperWave(LooperNode* n, float h, float w)
   {
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const ImVec2 br(origin.x + w, origin.y + h);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const bool isLight = IsThemeLight();
      const int st = n->CurrentState();
      const Transport& tr = Transport::Instance();
      const double bpm = std::max(1.0f, tr.Tempo());
      const double bar = std::max(1e-6, tr.BeatsPerBar());

      AudioViz::Fill(dl, origin, br);
      dl->PushClipRect(origin, br, true);
      const float midY = origin.y + h * 0.5f;
      AudioViz::MidLine(dl, origin.x, br.x, midY);

      const float len = n->LengthSeconds();
      const float tgt = n->TargetSeconds();
      float span = (st == LooperNode::kRecording && tgt > 0.0f) ? tgt : len;
      if (span <= 0.0f && n->take > 0)
      {
         const double beats = MusicTime::BeatsFor((MusicTime::RateDivision)std::clamp(n->take - 1, 0, MusicTime::kNumRateDivisions - 1));
         span = (float)(beats * 60.0 / bpm); // the take window it would record
      }
      const ImU32 recCol = isLight ? tok::Base(tok::col::state_err) : tok::Base(tok::col::state_err_pressed);

      if (span > 0.0f)
      {
         const double beats = (double)span * bpm / 60.0;
         if (std::fabs(beats - std::round(beats)) < std::max(0.03, beats * 0.01) && beats >= 1.0 && beats <= 128.0)
         {
            const int nb = (int)std::lround(beats);
            for (int b = 0; b <= nb; b++)
            {
               const float x = origin.x + w * (float)b / (float)nb;
               const bool isBar = std::fmod((double)b, bar) < 1e-6;
               const ImU32 tc = isLight ? tok::U32(tok::sampler_tc_shade_sm, isBar ? tok::sampler_looper_wave_tc_3_alpha : tok::sampler_tc_alpha_lg) : tok::U32(tok::sampler_tc_shade_lg, isBar ? tok::sampler_looper_wave_tc_4_alpha : tok::sampler_tc_alpha_sm);
               if (isBar)
                  dl->AddLine(ImVec2(x, origin.y), ImVec2(x, br.y), tc, tok::sampler_looper_wave_stroke);
               else
               {
                  dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + tok::space_1_5), tc, tok::sampler_looper_wave_stroke);
                  dl->AddLine(ImVec2(x, br.y - tok::space_1_5), ImVec2(x, br.y), tc, tok::sampler_looper_wave_stroke);
               }
            }
         }
      }

      if (len > 0.0f)
      {
         const float total = std::max(span, len);
         const float colW = w / (float)LooperNode::kWaveCols;
         const ImU32 col = isLight ? tok::Base(tok::col::accent, tok::sampler_looper_wave_accent_alpha) : tok::Base(tok::col::accent_alt, tok::sampler_looper_wave_accent_alt_alpha);
         for (int c = 0; c < LooperNode::kWaveCols; c++)
         {
            if (total * (float)c / (float)LooperNode::kWaveCols >= len)
               break;
            const float x = origin.x + colW * (float)c;
            const float top = midY - n->waveMax[c] * h * tok::sampler_top_ratio;
            const float bot = midY - n->waveMin[c] * h * tok::sampler_bot_ratio;
            dl->AddRectFilled(ImVec2(x, std::min(top, midY - tok::px_align)), ImVec2(x + std::max(1.0f, colW), std::max(bot, midY + tok::px_align)), col);
         }
      }

      if (st == LooperNode::kPlaying || st == LooperNode::kOverdubbing || st == LooperNode::kStopped)
      {
         const float x = origin.x + w * std::clamp(n->Position01(), 0.0f, 1.0f);
         dl->AddLine(ImVec2(x, origin.y), ImVec2(x, br.y),
                     isLight ? tok::Base(tok::col::state_warn) : tok::Base(tok::col::role_modulation, tok::sampler_line_alpha_lg), tok::sampler_line_stroke_lg);
      }
      else if (st == LooperNode::kRecording)
      {
         const float f = tgt > 0.0f ? std::clamp(len / tgt, 0.0f, 1.0f) : 1.0f;
         const float x = origin.x + w * f;
         dl->AddRectFilled(origin, ImVec2(x, br.y), tok::U32(tok::sampler_fill_shade, isLight ? tok::sampler_looper_wave_col_2_alpha : tok::sampler_fill_alpha_sm));
         dl->AddLine(ImVec2(x, origin.y), ImVec2(x, br.y), recCol, tok::sampler_line_stroke_lg);
      }

      if (st == LooperNode::kEmpty)
         EmptyState::DrawCaption(origin, br, T("No loop yet"));
      else if (st == LooperNode::kArmed)
         EmptyState::DrawCaption(origin, br, T("Waiting for the next grid line"));
      dl->PopClipRect();
      AudioViz::Border(dl, origin, br);
      Ui::Claim(ImVec2(w, h));
   }
   // ui-content-end


   void DrawLooperBody(GraphNode& gn, LooperNode* n)
   {
      char stat[128];
      LooperStatusText(n, stat, sizeof(stat));
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      // Rec / Play / Dub / Clear / Undo: the Sampler's button height and
      // drawing, five across the body, each with a CV gate pin. Rec is a plain
      // button that goes red as "Stop" while a take is armed or recording;
      // Play and Dub are the blue toggles; Clear and Undo are momentary. Click
      // or CV rising edge presses.
      {
         static const char* kIds[LooperNode::kNumButtons] = { "rec", "play", "dub", "clear", "undo" };
         const int st = n->CurrentState();
         const bool recActive = st == LooperNode::kRecording || st == LooperNode::kArmed;
         const bool playActive = st == LooperNode::kPlaying || st == LooperNode::kOverdubbing;
         const bool dubActive = st == LooperNode::kOverdubbing;
         const float gapX = ImGui::GetStyle().ItemSpacing.x;
         const float cellW = (gAudioContentW + gapX) / (float)LooperNode::kNumButtons;
         const float btnW = std::min(tok::sampler_btn_w_max, cellW - tok::space_4 - gapX);
         const float x0 = gAudioContentX;
         const float y0 = ImGui::GetCursorScreenPos().y;
         const float rowH = ImGui::GetFrameHeight();
         for (int b = 0; b < LooperNode::kNumButtons; b++)
         {
            ImGui::SetCursorScreenPos(ImVec2(x0 + (float)b * cellW, y0));
            const char* label = b == LooperNode::kRec ? (recActive ? "Stop" : "Rec")
                              : b == LooperNode::kPlay ? (playActive ? "Stop" : "Play")
                              : b == LooperNode::kDub ? "Dub" : b == LooperNode::kClear ? "Clear" : "Undo";
            const int style = b == LooperNode::kRec ? (recActive ? 1 : 0)
                            : b == LooperNode::kPlay ? 2 : b == LooperNode::kDub ? 2 : 0;
            const bool lit = b == LooperNode::kPlay ? playActive : b == LooperNode::kDub ? dubActive : false;
            n->SetButtonLevel(b, DrawGateControl(kIds[b], label, btnW, style, lit));
         }
         ImGui::SetCursorScreenPos(ImVec2(x0, y0));
         Ui::Claim(ImVec2(gAudioContentW, rowH));
      }

      Ui::Spacer(Ui::Space::S1_5);
      DrawLooperWave(n, 140.0f, AudioFullWidth());
      Ui::Spacer(Ui::Space::S1_5);

      // Same rows, ranges and formats as the Sampler. Draw order is the pin
      // numbering: append only.
      AudioSlider("finetune", &n->finetune, params::Looper::finetune_lo, params::Looper::finetune_hi, "%.0f c", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("pitch", &n->pitch, params::Looper::pitch_lo, params::Looper::pitch_hi, "%.1f st", AudioHalfWidth());
      AudioSlider("speed", &n->speed, params::Looper::speed_lo, params::Looper::speed_hi, "%.2fx", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("volume", &n->volume, 0.0f, 1.0f, "%.2f", AudioHalfWidth());
      AudioSlider("fade in", &n->fadeIn, params::Looper::fade_in_lo, params::Looper::fade_in_hi, "%.0f ms", AudioHalfWidth());
      FormParts::Inline();
      AudioSlider("fade out", &n->fadeOut, params::Looper::fade_out_lo, params::Looper::fade_out_hi, "%.0f ms", AudioHalfWidth());

      {
         AudioKnobRow row(tok::sampler_looper_body_audio_knob_row_layout, tok::sampler_row_layout_lg, tok::sampler_row_layout_sm, false);
         std::vector<std::string> takeOptions;
         takeOptions.push_back("free");
         for (const std::string& s : MusicTime::RateDivisionList())
            takeOptions.push_back(s);
         row.Dropdown("take", takeOptions, n->take, [n](int i) { PushUndoCheckpoint(); n->take = i; });
         bool changed = false;
         row.Checkbox("sync", &n->syncStart, &changed);
         if (changed)
            PushUndoCheckpoint();
         row.Checkbox("thru", &n->thru, &changed);
         if (changed)
            PushUndoCheckpoint();
         row.End();
      }
      EndAudioBody();
   }


   // ---- MPC --------------------------------------------------------------
   // ---- MPC modulation addressing ------------------------------------------
   // Every pad's every param is a modulation destination with an address that is
   // a function of (pad, param) ONLY: floats at explicit ids
   // MpcNode::ParamId(pad, k) (100 + pad * 5 + k), the mode at a label-hashed
   // discrete slot whose label carries the pad ("pad N mode##mpcmodeN"). The
   // selected pad only decides which pad's widgets are DRAWN; the other fifteen
   // register through exactly the same calls under gParamRegisterOnly (the EQ's
   // hidden-band mechanism), so a cable never rebinds, retargets or stops
   // driving when the selection moves.
   const std::vector<std::string>& MpcModeList()
   {
      static const std::vector<std::string> kModes = { "one shot", "gate", "loop" };
      return kModes;
   }

   std::string MpcModeLabel(int pad)
   {
      char buf[48];
      snprintf(buf, sizeof(buf), "pad %d mode##mpcmode%d", pad + 1, pad);
      return buf;
   }

   std::string MpcParamName(int pad, int k)
   {
      char buf[48];
      snprintf(buf, sizeof(buf), "pad %d %s", pad + 1, MpcNode::Info(k).name);
      return buf;
   }

   // Sync: Pattern A of the rhythmic-quantization-standard ("Synced"/"Free" then
   // the canonical division list), one pair per pad. Index 0 is Synced.
   const std::vector<std::string>& MpcSyncList()
   {
      static const std::vector<std::string> kSync = { "Synced", "Free" };
      return kSync;
   }

   std::string MpcDiscreteLabel(int pad, int which)
   {
      char buf[48];
      if (which == kMpcMode)
         return MpcModeLabel(pad);
      snprintf(buf, sizeof(buf), which == kMpcSync ? "pad %d sync##mpcsync%d" : "pad %d rate##mpcdiv%d", pad + 1, pad);
      return buf;
   }

   int* MpcDiscreteValue(MpcNode* n, int pad, int which)
   {
      pad = MpcNode::Clamp(pad);
      return which == kMpcMode ? &n->padMode[pad] : (which == kMpcSync ? &n->padSync[pad] : &n->padDiv[pad]);
   }

   const std::vector<std::string>& MpcDiscreteList(int which)
   {
      return which == kMpcMode ? MpcModeList() : (which == kMpcSync ? MpcSyncList() : MusicTime::RateDivisionList());
   }

   int MpcDiscreteMax(int which)
   {
      return which == kMpcMode ? 2 : (which == kMpcSync ? 1 : (int)MusicTime::kNumRateDivisions - 1);
   }

   // Registers (never draws) one of `pad`'s dropdown params; applies a driven value.
   void RegisterMpcPadDiscrete(MpcNode* n, int pad, int which)
   {
      const std::string label = MpcDiscreteLabel(pad, which);
      int* value = MpcDiscreteValue(n, pad, which);
      const int hi = MpcDiscreteMax(which);
      const DiscreteParamHandle h = RegisterDiscreteParam(label.c_str(), (float)*value, (float)hi,
                                                          /*isBool=*/false, &MpcDiscreteList(which));
      if (h.driven)
         *value = std::clamp((int)lroundf(h.value), 0, hi);
   }

   // Registers (never draws) `pad`'s float params (the drawn pad's are the real widgets).
   void RegisterMpcPadFloats(MpcNode* n, int pad)
   {
      const bool saved = gParamRegisterOnly;
      gParamRegisterOnly = true;
      for (int k = 0; k < MpcNode::kNumPadParams; k++)
      {
         const MpcNode::ParamInfo& info = MpcNode::Info(k);
         const std::string name = MpcParamName(pad, k);
         ModSlider(info.name, n->PadParamPtr(pad, k), info.lo, info.hi, info.fmt, params::sampler::register_mpc_pad_floats_lo, /*audioStyle=*/true, params::sampler::register_mpc_pad_floats_hi,
                   nullptr, nullptr, MpcNode::ParamId(pad, k), name.c_str());
      }
      gParamRegisterOnly = saved;
   }

   // Register every pad's params in fixed order, whatever is selected:
   // DiscreteParamSlot probes on a hash collision in first-seen order, so the
   // order the dropdowns first register in must not depend on the selection. The
   // 16 mode dropdowns go first (as before sync existed), then the 16 sync, then
   // the 16 division ones. `drawnPad` (-1: none) keeps its float sliders for the
   // real widgets (its dropdowns are still registered here, then re-registered,
   // same slot, by the real dropdowns).
   void RegisterMpcParams(MpcNode* n, int drawnPad)
   {
      for (int p = 0; p < MpcNode::kPads; p++)
         if (p != drawnPad)
            RegisterMpcPadFloats(n, p);
      for (int which = 0; which < kMpcNumDiscrete; which++)
         for (int p = 0; p < MpcNode::kPads; p++)
            RegisterMpcPadDiscrete(n, p, which);
   }

   // Pin ids currently bound on `pad` (floats then the dropdown slots).
   std::vector<int> MpcPadBoundPins(MpcNode* n, int pad, int nodeIndex)
   {
      (void)n;
      std::vector<int> pins;
      for (int k = 0; k < MpcNode::kNumPadParams; k++)
         if (Modulation::Instance().IsModulated(nodeIndex, MpcNode::ParamId(pad, k)))
            pins.push_back(MpcNode::ParamId(pad, k));
      for (int which = 0; which < kMpcNumDiscrete; which++)
      {
         const int slot = DiscreteParamSlot(nodeIndex, MpcDiscreteLabel(pad, which));
         if (Modulation::Instance().IsModulated(nodeIndex, slot))
            pins.push_back(slot);
      }
      return pins;
   }


   // Routes a dropped audio file to a pad: the pad under the drop, else the
   // selected-pad waveform's box (the selected pad), else the first empty pad,
   // else the selected pad. Further files in one drop fill the next empty pads.
   void MpcDropFiles(MpcNode* n, float cx, float cy, const std::vector<std::string>& paths)
   {
      int pad = n->PadAtCanvas(cx, cy);
      if (pad < 0 && cx >= n->waveRect[0] && cx <= n->waveRect[2] && cy >= n->waveRect[1] && cy <= n->waveRect[3])
         pad = MpcNode::Clamp(n->selectedPad);
      if (pad < 0)
      {
         pad = n->NextEmptyPad(0);
         if (pad < 0)
            pad = MpcNode::Clamp(n->selectedPad);
      }
      for (const std::string& path : paths)
      {
         if (pad < 0)
            break;
         if (n->LoadPad(pad, path))
            n->selectedPad = pad;
         const int next = n->NextEmptyPad(pad + 1);
         pad = (next >= 0 && next != pad) ? next : -1;
      }
   }


   void DrawMpcBody(GraphNode& gn, MpcNode* n)
   {
      int loaded = 0;
      for (int p = 0; p < MpcNode::kPads; p++)
         loaded += n->PadLoaded(p) ? 1 : 0;
      char stat[112];
      if (loaded == 0)
         snprintf(stat, sizeof(stat), "empty - drop samples here, then click a pad or send notes 36-51");
      else
         snprintf(stat, sizeof(stat), "%d/16 loaded - click a pad or send notes 36-51", loaded);
      BeginAudioBody(gn.index, gn.category, MpcNodeWidth(), stat);
      const bool isLight = IsThemeLight();
      const double now = ImGui::GetTime();
      int openLoadPad = -1;
      const int sel = MpcNode::Clamp(n->selectedPad);
      n->selectedPad = sel;

      // The 15 pads that are not drawn this frame register under
      // gParamRegisterOnly (see the addressing note above), the selected one
      // through its real widgets below. Same fixed pad order every frame.
      RegisterMpcParams(n, sel);
      std::vector<int> boundPins[MpcNode::kPads];
      for (int p = 0; p < MpcNode::kPads; p++)
         boundPins[p] = MpcPadBoundPins(n, p, gn.index);

      // 4x4 pad grid, pad 1 bottom-left like a hardware MPC. Every pad is a
      // perfect square (kMpcPadSide, and the node is widened to fit them: see
      // MpcNodeWidth), with a gate (CV trigger) pin in a 16 px gutter to its left.
      {
         const float gap = ImGui::GetStyle().ItemSpacing.x;
         const float pinW = kMpcPinGutter;
         const float side = kMpcPadSide;
         const float cellW = pinW + side;
         const float x0 = gAudioContentX;
         const float y0 = ImGui::GetCursorScreenPos().y;
         static const char* kModeTag[3] = { "shot", "gate", "loop" };
         for (int row = 0; row < 4; row++)
         {
            for (int col = 0; col < 4; col++)
            {
               const int pad = (tok::sampler_mpc_body_gap - row) * tok::sampler_pad_ratio + col;
               char id[16];
               snprintf(id, sizeof(id), "pad%d", pad + 1);
               ImGui::SetCursorScreenPos(ImVec2(x0 + (float)col * (cellW + gap), y0 + (float)row * (side + gap)));
               const bool isLoaded = n->PadLoaded(pad);
               const bool isSel = pad == sel;
               const bool playing = n->PadPlaying(pad);
               const bool anyMod = !boundPins[pad].empty();
               ImVec2 modDot(0.0f, 0.0f);
               bool activated = false;
               const bool level = DrawGateButton(id, cellW, side,
                  [&](ImDrawList* dl, ImVec2 mn, ImVec2 mx, bool hovered, bool lvl)
                  {
                     n->padRect[pad][0] = mn.x; n->padRect[pad][1] = mn.y;
                     n->padRect[pad][2] = mx.x; n->padRect[pad][3] = mx.y;
                     if (hovered && MenuParts::RightPressed())
                        n->selectedPad = pad;
                     const bool hit = lvl || (now - n->padFlash[pad]) < tok::motion_s_pad_flash;
                     const bool lit = playing || hit;
                     const ImU32 green = isLight ? tok::Base(tok::col::state_ok_deep_mid) : tok::Base(tok::col::state_ok_dark_vivid_lo);
                     ImU32 fill = isLoaded ? (isLight ? tok::Base(tok::col::surface_hi) : tok::Base(tok::col::edge_lo))
                                           : (isLight ? tok::Base(tok::col::edge_hi) : tok::Base(tok::col::edge_deep));
                     if (hovered && !lit)
                        fill = isLight ? tok::Base(tok::col::surface_hi) : tok::Base(tok::col::edge_lo);
                     if (lit)
                        fill = green;
                     // ui-content-begin: instrument picture: the pads and their hits
                     dl->AddRectFilled(mn, mx, fill, tok::sampler_mpc_body_radius);
                     const ImU32 selCol = isLight ? tok::Base(tok::col::accent) : tok::Base(tok::col::accent_pale_muted_xlo);
                     const ImU32 edge = isLight ? tok::Base(tok::col::edge_mid_light_fixed) : tok::Base(tok::col::surface_lo_pale_fixed, tok::sampler_mpc_body_surface_lo_pale_fixed_alpha);
                     dl->AddRect(mn, mx, isSel ? selCol : edge, tok::sampler_mpc_body_radius, 0, isSel ? tok::sampler_mpc_body_stroke : tok::sampler_outline_stroke);
                     // ui-content-end

                     const ImU32 ink = lit ? tok::Base(tok::col::ink_white)
                                           : (isLoaded ? (isLight ? tok::Base(tok::col::edge_lo) : tok::Base(tok::col::surface_hi))
                                                       : tok::Base(tok::col::edge_mid));
                     const ImU32 dim = lit ? tok::Base(tok::col::ink_white, tok::sampler_mpc_body_ink_white_alpha) : (isLight ? tok::Base(tok::col::edge_lo_pale) : tok::Base(tok::col::text_secondary));
                     dl->PushClipRect(ImVec2(mn.x + 1.0f, mn.y + 1.0f), ImVec2(mx.x - 1.0f, mx.y - 1.0f), true);
                     // All text in the pad is the size of a slider's label
                     // (AudioLabelText): number and mode tag on top, name below.
                     const float lh = AudioLabelFontSize();
                     char num[16];
                     snprintf(num, sizeof(num), "%d", pad + 1);
                     AudioLabelText(dl, ImVec2(mn.x + tok::space_1_25, mn.y + tok::space_0_75), ink, num);
                     // Mode tag; a synced pad also shows its division ("loop 1/8").
                     // An empty pad has no mode to report yet, so it shows only its number.
                     char tag[32];
                     snprintf(tag, sizeof(tag), "%s", kModeTag[std::clamp(n->padMode[pad], 0, 2)]);
                     if (n->padSync[pad] == MpcNode::kSynced)
                        snprintf(tag, sizeof(tag), "%s %s", kModeTag[std::clamp(n->padMode[pad], 0, 2)],
                                 MusicTime::RateDivisionName(n->padDiv[pad]));
                     if (isLoaded)
                     {
                        const ImVec2 ts = AudioLabelSize(tag);
                        AudioLabelText(dl, ImVec2(mx.x - ts.x - tok::space_1_25, mn.y + tok::space_0_75), dim, tag);
                     }
                     if (isLoaded)
                     {
                        // Waveform, drawn as the Sampler draws its own: bars
                        // at 0.45 of the box either side of the mid line, no
                        // auto-gain.
                        const float wx0 = mn.x + tok::space_1_25, wx1 = mx.x - tok::space_1_25;
                        const float wTop = mn.y + lh + tok::sampler_w_top_gap, wBot = mx.y - lh - 7.0f;
                        AudioViz::Peaks(dl, n->padPeaks[pad], ImVec2(wx0, wTop), wx1 - wx0, wBot - wTop, 0.0, 1.0, lit);
                        const float cur = n->PadCursor(pad);
                        if (n->PadPlaying(pad) && cur >= 0.0f)
                        {
                           const float px = wx0 + (wx1 - wx0) * std::clamp(cur, 0.0f, 1.0f);
                           // ui-content-begin: instrument picture: the pads and their hits
                           dl->AddLine(ImVec2(px, wTop), ImVec2(px, wBot), tok::Role(tok::col::ink_white, tok::sampler_line_alpha_sm), tok::sampler_line_stroke_sm);
                           // ui-content-end
                        }
                        std::string nm = n->PadName(pad);
                        const size_t dot = nm.find_last_of('.');
                        if (dot != std::string::npos && dot > 0)
                           nm.resize(dot);
                        dl->PushClipRect(ImVec2(mn.x + 1.0f, mn.y + 1.0f), ImVec2(mx.x - tok::space_4, mx.y - 1.0f), true);
                        AudioLabelText(dl, ImVec2(mn.x + tok::space_1_25, mx.y - lh - tok::space_1), dim, nm.c_str());
                        dl->PopClipRect();
                     }
                     else
                     {
                        const char* hint = "+ load";
                        const ImVec2 hs = AudioLabelSize(hint);
                        AudioLabelText(dl, ImVec2((mn.x + mx.x - hs.x) * 0.5f, (mn.y + mx.y - hs.y) * 0.5f), dim, hint);
                     }
                     // Modulation indicator: an orange dot at the bottom right
                     // of any pad with a bound param (any of its nine).
                     modDot = ImVec2(mx.x - tok::space_2, mx.y - tok::space_2);
                     if (anyMod)
                     {
                        // ui-content-begin: instrument picture: the pads and their hits
                        dl->AddCircleFilled(modDot, tok::sampler_mpc_body_r, isLight ? tok::Base(tok::col::state_warn) : tok::Base(tok::col::role_modulation));
                        dl->AddCircle(modDot, tok::sampler_mpc_body_r, isLight ? tok::Base(tok::col::edge_mid) : tok::Base(tok::col::surface_lo), tok::sampler_mpc_body_segments, 1.0f);
                        // ui-content-end
                     }
                     dl->PopClipRect();
                  },
                  &activated);
               if (activated)
               {
                  n->selectedPad = pad;
                  if (!isLoaded)
                     openLoadPad = pad; // an empty pad has nothing to play: a click means "put a sample here"
               }
               if (level)
                  n->padFlash[pad] = now;
               n->SetPadHeld(pad, level, 1.0f);

               // A cable to an unselected pad's param has no slider on screen
               // to land on: anchor each bound one on the tile's dot, so the
               // link draws as a dotted cable to the pad (the same look as
               // the EQ's switched-away bands). The selected pad's cables
               // land on its real sliders below.
               if (!isSel && anyMod && modDot.x != 0.0f)
                  for (int slot : boundPins[pad])
                     NoteHiddenParamAnchor(gn.index, slot, modDot);
            }
         }
         ImGui::SetCursorScreenPos(ImVec2(x0, y0));
         Ui::Claim(ImVec2(gAudioContentW, tok::sampler_mpc_body_ratio * side + tok::sampler_mpc_spacer_h_sm * gap));
      }
      Ui::Spacer(Ui::Space::S1_5);

      // Selected pad: header, waveform (also the drop target), Load / Folder /
      // Clear, then Sampler-style slider rows for that pad's params.
      {
         const int cur = MpcNode::Clamp(n->selectedPad); // a right-click above may have moved it
         char header[96];
         if (n->PadLoaded(cur))
            snprintf(header, sizeof(header), "pad %d - %s", cur + 1, n->PadName(cur).c_str());
         else
            snprintf(header, sizeof(header), "pad %d - empty", cur + 1);
         BeginAudioSection(header);

         {
            const float w = AudioFullWidth();
            const float h = tok::sampler_h;
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const ImVec2 br(origin.x + w, origin.y + h);
            n->waveRect[0] = origin.x; n->waveRect[1] = origin.y; n->waveRect[2] = br.x; n->waveRect[3] = br.y;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const bool has = n->PadLoaded(cur);
            UiInteract::Hit("##mpcwave", ImVec2(w, h));
            const bool hov = ImGui::IsItemHovered();
            if (!has && ImGui::IsItemClicked(ImGuiMouseButton_Left))
               openLoadPad = cur;
            // Same drawing as DrawSamplerWaveform.
            AudioViz::Fill(dl, origin, br);
            dl->PushClipRect(origin, br, true);
            const float midY = origin.y + h * 0.5f;
            AudioViz::MidLine(dl, origin.x, br.x, midY);
            if (has)
            {
               AudioViz::Peaks(dl, n->padPeaks[cur], origin, w, h);
               const float at = n->PadCursor(cur);
               if (n->PadPlaying(cur) && at >= 0.0f)
               {
                  const float px = origin.x + w * std::clamp(at, 0.0f, 1.0f);
                  // ui-content-begin: instrument picture: the pads and their hits
                  dl->AddLine(ImVec2(px, origin.y), ImVec2(px, origin.y + h),
                              tok::U32(tok::sampler_mpc_pad_playhead, isLight), tok::sampler_line_stroke_sm);
                  // ui-content-end
               }
               if (hov && !n->padPeaks[cur].Empty())
               {
                  char val[32];
                  const float frac = std::clamp((ImGui::GetIO().MousePos.x - origin.x) / w, 0.0f, 1.0f);
                  snprintf(val, sizeof(val), "%s", UiFmt::Sec(frac * n->padPeaks[cur].Seconds()).c);
                  SetAudioReadout("time", val);
               }
            }
            else
               EmptyState::DrawCaption(origin, br, T("No sample loaded"));
            dl->PopClipRect();
            AudioViz::Border(dl, origin, br, (!has && hov) ? (isLight ? tok::Base(tok::col::accent) : tok::Base(tok::col::accent_pale_muted_xlo)) : 0);
            if (!has && hov)
               ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
         }
         Ui::Spacer(Ui::Space::S1_5);

         const float thirdW = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x * tok::sampler_mpc_third_w) / tok::sampler_third_w_ratio;
         if (ActionButton::Draw("Load...", ImVec2(thirdW, 0)))
            openLoadPad = cur;
         FormParts::Inline();
         if (ActionButton::Draw("Folder...", ImVec2(thirdW, 0)))
         {
            const std::string folder = Platform::OpenFolderDialog("Load a folder into the 16 pads");
            if (!folder.empty())
            {
               PushUndoCheckpoint();
               n->LoadFolder(folder);
            }
         }
         FormParts::Inline();
         Ui::BeginDisabled(!n->PadLoaded(cur));
         if (ActionButton::Draw("Clear", ImVec2(thirdW, 0)))
         {
            PushUndoCheckpoint();
            n->ClearPad(cur);
         }
         Ui::EndDisabled();
         Ui::Spacer(Ui::Space::S1_5);

         // Same rows, ranges and formats as the Sampler; float ids are fixed
         // per (pad, param) so the drawn pad can change without moving a cable.
         auto slider = [&](int k, float width)
         {
            const MpcNode::ParamInfo& info = MpcNode::Info(k);
            const std::string name = MpcParamName(cur, k);
            AudioSlider(info.name, n->PadParamPtr(cur, k), info.lo, info.hi, info.fmt, width, nullptr, nullptr,
                        MpcNode::ParamId(cur, k), name.c_str());
         };
         // Two-column grid, five rows: timing (sync | rate), tuning, level,
         // pan | mode, fades. The rate (division) dropdown is greyed while the pad
         // is Free; it stays registered, so a cable on it survives.
         auto dropdown = [&](int which, float width)
         {
            const std::string label = MpcDiscreteLabel(cur, which);
            int* value = MpcDiscreteValue(n, cur, which);
            DropdownButton(label.c_str(), MpcDiscreteList(which), *value,
                           [value](int i) { PushUndoCheckpoint(); *value = i; }, width, /*showCaption=*/false);
         };
         dropdown(kMpcSync, AudioHalfWidth());
         FormParts::Inline();
         Ui::BeginDisabled(n->padSync[cur] != MpcNode::kSynced);
         dropdown(kMpcDiv, AudioHalfWidth());
         Ui::EndDisabled();
         slider(MpcNode::kFine, AudioHalfWidth());
         FormParts::Inline();
         slider(MpcNode::kPitch, AudioHalfWidth());
         slider(MpcNode::kSpeed, AudioHalfWidth());
         FormParts::Inline();
         slider(MpcNode::kVolume, AudioHalfWidth());
         slider(MpcNode::kPan, AudioHalfWidth());
         FormParts::Inline();
         dropdown(kMpcMode, AudioHalfWidth());
         slider(MpcNode::kFadeIn, AudioHalfWidth());
         FormParts::Inline();
         slider(MpcNode::kFadeOut, AudioHalfWidth());
         EndAudioSection();
      }
      EndAudioBody();

      if (openLoadPad >= 0)
      {
         const std::string path = Platform::OpenAudioDialog();
         if (!path.empty())
         {
            PushUndoCheckpoint();
            if (n->LoadPad(openLoadPad, path))
               n->selectedPad = openLoadPad;
         }
      }
   }
}
