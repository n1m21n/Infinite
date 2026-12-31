// Plugin, audio-out, analog and audio-node dispatch bodies (moved verbatim from main.cpp).
#include "app/ui/design/TokenColors.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/Tip.h"
#include "app/AppShared.h"
#include "app/ui/design/DrawParam.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"

namespace app
{
   // The hosted-plugin body. Its own controls stay minimal on purpose (the
   // node is a shell around someone else's plugin, not an instrument of its
   // own): the plugin's name, an open-editor button, bypass, and configure.
   // Everything below the header is mapped plugin parameters.
   //
   // Two structural rules this body has to keep:
   //
   //  - No ModSlider/ModKnob call may come BEFORE the mapping grid, and none
   //    may come AFTER it. Modulation bindings are keyed by (nodeIndex,
   //    paramIndex) where paramIndex is this body's ModSlider call order
   //    (gParamCounter), so anything drawn around the grid would shift every
   //    row's pin identity as rows appear and disappear. That is also why
   //    mapping slots are positional and never compacted, and why hiding
   //    trailing unassigned rows is safe when hiding a middle one would not be.
   //  - The open-editor button's label is ASCII. The UI font is loaded with no
   //    glyph range (only Basic Latin is guaranteed), so a Unicode arrow would
   //    render as a literal '?'.
   void DrawPluginBody(GraphNode& gn, AudioPluginNode* n)
   {
      char stat[200];
      if (!n->HasPlugin())
         snprintf(stat, sizeof(stat), "no plugin - drag one from the Plugins panel");
      else if (n->IsLoading())
         snprintf(stat, sizeof(stat), "loading %s...", n->PluginDisplayName().c_str());
      else if (!n->IsReady())
         snprintf(stat, sizeof(stat), "%s - %s", n->PluginDisplayName().c_str(), n->Status().c_str());
      else
         // "au" was the plugin *format*; this is the kind (effect vs.
         // instrument/music-effect), which is what a user picking a node
         // apart actually wants to know at a glance.
         snprintf(stat, sizeof(stat), "%s - %s - %d param%s mapped", n->PluginDisplayName().c_str(),
                  n->AcceptsNotes() ? "instrument" : "effect", n->AssignedCount(),
                  n->AssignedCount() == 1 ? "" : "s");
      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      // --- header row ---
      const bool ready = n->IsReady();
      const bool editorOpen = n->EditorIsOpen();
      if (!ready)
         Ui::BeginDisabled();
      // "open" / "close", not a glyph - see the note above about the font.
      if (ActionButton::Draw(editorOpen ? "close" : "open", ImVec2(tok::audio_node_close_x, 0)))
         n->ToggleEditor();
      if (!ready)
         Ui::EndDisabled();
      if (ImGui::IsItemHovered())
         SetAudioReadout("editor", editorOpen ? "open" : "closed");

      Ui::SameRow();
      bool bypass = n->bypass;
      if (AudioToggleButton("bypass", &bypass, 66.0f))
      {
         PushUndoCheckpoint();
         n->bypass = bypass;
      }

      Ui::SameRow();
      bool configuring = n->Configuring();
      if (!ready)
         Ui::BeginDisabled();
      if (AudioToggleButton("configure", &configuring, 84.0f))
         n->SetConfiguring(configuring);
      if (!ready)
         Ui::EndDisabled();
      if (ImGui::IsItemHovered())
         SetAudioReadout("configure", configuring ? "touch a control in the plugin" : "off");

      // Right-aligned unload, anchored off the declared body width rather than
      // GetContentRegionAvail - see DrawSamplerBody's comment on why the live
      // width collides with the node's resize hit-zone.
      if (n->HasPlugin())
      {
         const float unloadW = tok::audio_node_unload_w;
         Ui::SameRow();
         ImGui::SetCursorScreenPos(ImVec2(gAudioContentX + gAudioContentW - unloadW,
                                          ImGui::GetCursorScreenPos().y));
         if (ActionButton::Draw("unload", ImVec2(unloadW, 0)))
         {
            PushUndoCheckpoint();
            n->Unload();
         }
      }

      Ui::Spacer(Ui::Space::S1);

      // --- fallback parameter picker ---
      // Learn alone is not enough: plenty of plugin editors don't notify the
      // host on every control, and a user whose plugin is one of those would
      // otherwise have no way to map anything at all.
      if (ready && !n->AvailableParams().empty())
      {
         BeginAudioSection("map a parameter");
         static int sPickIndex = 0;
         const std::vector<Platform::PluginParamInfo>& params = n->AvailableParams();
         sPickIndex = std::clamp(sPickIndex, 0, (int)params.size() - 1);
         std::vector<std::string> names;
         names.reserve(params.size());
         for (const Platform::PluginParamInfo& p : params)
            names.push_back(p.displayName);
         // Not a plain BeginCombo: this body is drawn inside ed::Begin()/End(),
         // whose canvas transform ImGui popups don't participate in - a combo
         // opened directly here lands unscaled at the wrong screen position.
         // AudioBareDropdown defers the popup to the once-per-frame draw at
         // canvas scale instead (see its own comment).
         AudioBareDropdown("##pluginparampick", names, sPickIndex, [](int i) { sPickIndex = i; },
                           gAudioContentW - tok::audio_node_plugin_pick_btn_w - ImGui::GetStyle().ItemSpacing.x);
         Ui::SameRow();
         if (ActionButton::Draw("map", ImVec2(tok::audio_node_map_x, 0)))
         {
            PushUndoCheckpoint();
            n->MapParameter(params[sPickIndex].address);
         }
         EndAudioSection();
      }

      // --- the mapping grid ---
      // Two columns, growing downward as the user maps more. Every row is a
      // ModSlider, which is what makes these real params: each gets its own
      // modulation pin, typed edit, expression support and undo, exactly like
      // any other param in the app.
      const int highest = n->HighestAssignedSlot();
      // One spare row while configuring, so there is somewhere visible for the
      // next learned param to land. Safe only because nothing is drawn after
      // the grid - see this function's header comment.
      int rows = highest + 1;
      if (n->Configuring() && rows < AudioPluginNode::kMaxMappedParams)
         rows++;

      if (rows <= 0)
      {
         ImGui::TextDisabled(ready ? "turn on configure, then touch a control in the plugin"
                                   : "no parameters mapped");
      }

      const float cellW = AudioHalfWidth();
      for (int i = 0; i < rows; i++)
      {
         AudioPluginNode::Mapping& m = n->mappings[i];
         if ((i % 2) == 1)
            Ui::SameRow();

         if (m.assigned)
         {
            // The label carries the slot index so two identically-named plugin
            // params (common: "Gain" on each of four bands) stay tellable
            // apart, and so ModSlider's own ImGui id is unique per row.
            char label[96];
            snprintf(label, sizeof(label), "%s##map%d", m.displayName.c_str(), i);
            if (n->Configuring())
            {
               const float unmapBtnW = ImGui::CalcTextSize("x").x + ImGui::GetStyle().FramePadding.x * tok::audio_node_unmap_btn_w_ratio + tok::space_0_5;
               ModSlider(label, &m.value, m.minValue, m.maxValue, "%.3f", cellW - unmapBtnW - tok::space_1, /*audioStyle=*/true);
               Ui::SameRow(Ui::Space::S0_5);
               ImGui::PushID(i + 40000);
               ImGui::PushStyleColor(ImGuiCol_Button, tok::RoleV4(tok::col::ink_black, 0.0f));
               ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tok::RoleV4(tok::col::state_err_hover));
               ImGui::PushStyleColor(ImGuiCol_ButtonActive, tok::RoleV4(tok::col::state_err_dark_muted));
               if (ActionButton::Draw("x"))
               {
                  PushUndoCheckpoint();
                  Modulation::Instance().Unbind(gn.index, i);
                  Modulation::Instance().ClearExpression(gn.index, i);
                  n->UnmapSlot(i);
               }
               ImGui::PopStyleColor(3);
               ImGui::PopID();
            }
            else
            {
               ModSlider(label, &m.value, m.minValue, m.maxValue, "%.3f", cellW, /*audioStyle=*/true);
            }
         }
         else
         {
            // An unassigned row still consumes a ModSlider call (and therefore
            // a paramIndex) so that assigning it later doesn't renumber every
            // row after it. It is drawn read-only against a dead scratch value.
            static float sUnassigned = 0.0f;
            sUnassigned = 0.0f;
            char label[32];
            snprintf(label, sizeof(label), "unassigned##map%d", i);
            Ui::BeginDisabled();
            ModSlider(label, &sUnassigned, 0.0f, 1.0f, "%.0f", cellW, /*audioStyle=*/true);
            Ui::EndDisabled();
         }
      }

      EndAudioBody();
   }


   // Filename for a fresh recording that doesn't collide with anything
   // already in `dir`: Infinite-<patchname>-001.ext, -002, ... <patchname>
   // falls back to "Untitled" for an unsaved patch, same fallback the title
   // bar uses. `dir` may be "" (only used to probe collisions, e.g. for the
   // Choose... dialog's suggested name), in which case every candidate is
   // reported free.
   std::string DefaultRecordingFileName(const std::string& dir, const std::string& ext = "wav")
   {
      std::string base = gPatchPath.empty() ? "Untitled" : AppPaths::FsPath(gPatchPath).filename().u8string();
      const size_t dot = base.find_last_of('.');
      if (dot != std::string::npos)
         base = base.substr(0, dot);

      for (int i = 1; i < 1000; i++)
      {
         char name[256];
         snprintf(name, sizeof(name), "Infinite-%s-%s.%s", base.c_str(), UiFmt::Pad3(i).c, ext.c_str());
         if (dir.empty())
            return name;
         struct stat st;
         if (stat((dir + "/" + name).c_str(), &st) != 0) // ENOENT: nothing there yet
            return name;
      }
      char fallback[256];
      snprintf(fallback, sizeof(fallback), "Infinite-%s.%s", base.c_str(), ext.c_str()); // search exhausted, overwrite
      return fallback;
   }


   // Where the next recording lands: the folder last picked via Choose...,
   // or the user's Desktop when nothing has been picked yet.
   std::string RecordingDirFor(const AudioOutputNode* n)
   {
      if (!n->recordDirectory.empty())
         return n->recordDirectory;
      return AppPaths::DesktopDir();
   }


   void DrawAudioOutBody(GraphNode& gn, AudioOutputNode* n)
   {
      const bool recording = n->IsRecording();
      const bool audioOn = AudioEngine::Instance().SampleRate() > 0.0;
      char stat[96];
      if (recording)
      {
         const char* fmtStr = (n->formatIndex == 1) ? "FLAC" : (n->formatIndex == 2 ? "MP3" : "WAV");
         snprintf(stat, sizeof(stat), "REC %s  %s  %s", fmtStr, UiFmt::Sec(n->ElapsedSeconds()).c, UiFmt::KB((double)n->FileSizeBytes() / 1024.0).c);
      }
      else
      {
         snprintf(stat, sizeof(stat), "%s", audioOn ? "device output - running" : "device output");
      }

      BeginAudioBody(gn.index, gn.category, kAudioNarrowWidth, stat);
      Ui::Spacer(Ui::Space::S1);

      const bool canRecord = !Platform::PluginModeActive(); // inside a DAW the DAW records
      // Format selector: WAV | FLAC | MP3
      if (canRecord)
      {
      Ui::BeginDisabled(recording);
      const float fmtBtnW = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x * tok::audio_node_out_body_ratio) / tok::audio_node_fmt_btn_w_ratio;
      const char* fmtNames[] = { "WAV", "FLAC", "MP3" };
      for (int i = 0; i < 3; i++)
      {
         const bool active = (n->formatIndex == i);
         if (active)
            PushSelectedButtonColors();
         if (ActionButton::Draw(fmtNames[i], ImVec2(fmtBtnW, 0)))
         {
            n->formatIndex = i;
            gPatchDirty = true;
         }
         if (active)
            PopSelectedButtonColors();
         if (i < 2)
            Ui::SameRow();
      }
      Ui::EndDisabled();
      Ui::Spacer(Ui::Space::S0_5);
      }

      // Live: skip alignment against other Audio Outs (see AudioOutputNode::live).
      {
         const bool wasLive = n->live;   // the click flips n->live between Push and Pop
         if (wasLive)
            PushSelectedButtonColors();
         if (ActionButton::Draw("live##audioOutLive", ImVec2(AudioFullWidth(), 0)))
         {
            PushUndoCheckpoint();
            n->live = !n->live;
            gPatchDirty = true;
            RebuildAudioTopology();
         }
         if (wasLive)
            PopSelectedButtonColors();
         if (ImGui::IsItemHovered())
            SetAudioReadout("live", n->live ? "not delayed to match other outputs" : "aligned with other outputs");
      }
      Ui::Spacer(Ui::Space::S0_5);

      // Record/Stop is the only control that ever starts or stops a
      // recording - Choose... below only ever changes where the *next*
      // recording will land, never triggers one itself, so picking a folder
      // can't be mistaken for pressing Record.
      if (canRecord)
      {
      const float btnW = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x) / tok::audio_node_btn_w_ratio;
      Ui::BeginDisabled(!recording && !audioOn);
      if (ActionButton::Draw(recording ? "Stop##audioOutRec" : "Record##audioOutRec", ImVec2(btnW, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         if (recording)
         {
            n->StopRecording();
         }
         else
         {
            const std::string ext = (n->formatIndex == 1) ? "flac" : (n->formatIndex == 2 ? "mp3" : "wav");
            const std::string dir = RecordingDirFor(n);
            n->StartRecording(dir + "/" + DefaultRecordingFileName(dir, ext));
         }
      }
      if (!recording && !audioOn && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
         Tip::Show("press Start Audio in the toolbar first");
      Ui::EndDisabled();
      Ui::SameRow();

      Ui::BeginDisabled(recording);
      if (ActionButton::Draw("Choose...##audioOutChoose", ImVec2(btnW, 0)))
      {
         const std::string chosen = Platform::OpenFolderDialog("Choose recording folder", RecordingDirFor(n));
         if (!chosen.empty())
         {
            n->recordDirectory = chosen;
            gPatchDirty = true;
         }
      }
      Ui::EndDisabled();

      const std::string destLabel = n->recordDirectory.empty() ? std::string("~/Desktop") : n->recordDirectory;
      ImGui::TextColored(tok::RoleV4(tok::col::text_secondary), "%s", destLabel.c_str());
      }

      if (n->DroppedSampleCount() > 0)
         ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "dropped samples - device can't keep up");

      // A finished take that went over full scale was written clipped; the
      // line stays until the next take starts.
      if (!recording && n->TakePeak() > 1.0f)
         ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "last take clipped, +%s over",
                            UiFmt::Db(20.0f * std::log10(n->TakePeak())).c);  // ui-audit-ok: bytes (dB / bytes unit maths inside a formatter)

      // The summed output of every Audio Out went over full scale: the device
      // and a recorded file both hard-clip there. Held for 3 s after the last
      // over so a single peak is readable.
      {
         static uint64_t sSeenOvers = AudioEngine::Instance().MasterOverSamples();
         static double sLastOverTime = -1.0e9;
         const uint64_t overs = AudioEngine::Instance().MasterOverSamples();
         if (overs != sSeenOvers)
         {
            sSeenOvers = overs;
            sLastOverTime = ImGui::GetTime();
         }
         if (ImGui::GetTime() - sLastOverTime < tok::motion_s_clip_hold)
            ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "clipping +%s - lower the level",
                               UiFmt::Db(20.0f * std::log10(std::max(1.0f, AudioEngine::Instance().MasterOverPeak()))).c);   // ui-audit-ok: unit (dB value)
      }

      EndAudioBody();
   }


   // Export panel of the Spatial Mixer: record the binaural render (head facing
   // front) as WAV/FLAC, plus the terminal-output `live` switch. Same
   // Record/Choose behaviour as Audio Out.
   void DrawSpatialExportPanel(SpatialMixerNode* n)
   {
      const bool recording = n->IsRecording();
      const bool audioOn = AudioEngine::Instance().SampleRate() > 0.0;
      const bool canRecord = !Platform::PluginModeActive(); // inside a DAW the DAW records
      const float half = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x) / tok::audio_node_half_ratio;
      const float third = (AudioFullWidth() - ImGui::GetStyle().ItemSpacing.x * tok::audio_node_spatial_export_panel_ratio) / tok::audio_node_third_ratio;
      if (canRecord)
      {
      Ui::BeginDisabled(recording);
      const char* fmtNames[] = { "WAV", "FLAC" };
      for (int i = 0; i < 2; i++)
      {
         const bool active = (n->formatIndex == i);
         if (active)
            PushSelectedButtonColors();
         if (ActionButton::Draw(fmtNames[i], ImVec2(third, 0)))
         {
            n->formatIndex = i;
            gPatchDirty = true;
         }
         if (active)
            PopSelectedButtonColors();
         Ui::SameRow();
      }
      const bool wasBit24 = n->bit24;   // Push and Pop must read the same value: the click flips it between them
      if (wasBit24)
         PushSelectedButtonColors();
      if (ActionButton::Draw("24 bit##spatialDepth", ImVec2(third, 0)))
      {
         n->bit24 = !n->bit24;
         gPatchDirty = true;
      }
      if (wasBit24)
         PopSelectedButtonColors();
      if (ImGui::IsItemHovered())
         SetAudioReadout("depth", n->bit24 ? "24-bit file" : "16-bit file");
      Ui::EndDisabled();
      }

      const bool wasLive = n->live;
      if (wasLive)
         PushSelectedButtonColors();
      if (ActionButton::Draw("live##spatialLive", ImVec2(half, 0)))
      {
         PushUndoCheckpoint();
         n->live = !n->live;
         gPatchDirty = true;
         RebuildAudioTopology();
      }
      if (wasLive)
         PopSelectedButtonColors();
      if (ImGui::IsItemHovered())
         SetAudioReadout("live", n->live ? "not delayed to match other outputs" : "aligned with other outputs");
      Ui::SameRow();
      const bool wasStereo = (n->renderMode == 1);
      if (wasStereo)
         PushSelectedButtonColors();
      if (ActionButton::Draw(wasStereo ? "stereo##spatialMode" : "binaural##spatialMode", ImVec2(half, 0)))
      {
         PushUndoCheckpoint();
         n->renderMode = 1 - n->renderMode;
         gPatchDirty = true;
      }
      if (wasStereo)
         PopSelectedButtonColors();
      if (ImGui::IsItemHovered())
         SetAudioReadout("render", n->renderMode == 1 ? "speaker-safe pan, no ear filtering" : "headphones: ear filtering on");

      if (!canRecord)
         return;
      const float btnW = half;
      Ui::BeginDisabled(!recording && !audioOn);
      if (ActionButton::Draw(recording ? "Stop##spatialRec" : "Record##spatialRec", ImVec2(btnW, 0), (recording) ? ActionButton::Kind::Record : ActionButton::Kind::Plain))
      {
         if (recording)
            n->StopRecording();
         else
         {
            const std::string ext = (n->formatIndex == 1) ? "flac" : "wav";
            const std::string dir = n->recordDirectory.empty() ? AppPaths::DesktopDir() : n->recordDirectory;
            n->StartRecording(dir + "/" + DefaultRecordingFileName(dir, ext));
         }
      }
      Ui::EndDisabled();
      Ui::SameRow();
      Ui::BeginDisabled(recording);
      if (ActionButton::Draw("Choose...##spatialChoose", ImVec2(btnW, 0)))
      {
         const std::string chosen = Platform::OpenFolderDialog("Choose recording folder",
            n->recordDirectory.empty() ? AppPaths::DesktopDir() : n->recordDirectory);
         if (!chosen.empty())
         {
            n->recordDirectory = chosen;
            gPatchDirty = true;
         }
      }
      Ui::EndDisabled();
      if (recording)
         ImGui::TextColored(tok::RoleV4(tok::col::text_secondary), "REC %s  %s  (head facing front)",
                            UiFmt::Sec(n->ElapsedSeconds()).c, UiFmt::KB((double)n->FileSizeBytes() / 1024.0).c);  // ui-audit-ok: bytes (dB / bytes unit maths inside a formatter)
      else
         ImGui::TextColored(tok::RoleV4(tok::col::text_secondary), "%s",
                            n->recordDirectory.empty() ? "~/Desktop" : n->recordDirectory.c_str());
      if (n->DroppedSampleCount() > 0)
         ImGui::TextColored(tok::RoleV4(tok::col::text_warn), "dropped samples - device can't keep up");
   }


   namespace
   {
      using AnalogBodyRow = params::Row<AnalogNode>;
      const AnalogBodyRow kAnalogBodyRows1[] = {
         AnalogBodyRow::Knob<&AnalogNode::osc1Vol>("vol 1", 0.0f, 1.0f).Fmt("%.2f"),
         AnalogBodyRow::Knob<&AnalogNode::osc2Vol>("vol 2", 0.0f, 1.0f).Fmt("%.2f"),
         AnalogBodyRow::Toggle<&AnalogNode::sync>("sync"),
         AnalogBodyRow::Toggle<&AnalogNode::analog>("analog"),
      };
      const AnalogBodyRow kAnalogBodyRows2[] = {
         AnalogBodyRow::Knob<&AnalogNode::pw1>("pw", params::Analog::pw1_lo, params::Analog::pw1_hi).Fmt("%.2f"),
         AnalogBodyRow::Knob<&AnalogNode::voices>("voices", params::Analog::voices_lo, params::Analog::voices_hi).Fmt("%.0f"),
      };
      const AnalogBodyRow kAnalogBodyRows3[] = {
         AnalogBodyRow::Knob<&AnalogNode::detune>("detune", params::Analog::detune_lo, params::Analog::detune_hi).Fmt("%.1f c"),
         AnalogBodyRow::Knob<&AnalogNode::oscMix>("mix", 0.0f, 1.0f).Fmt("%.2f").Size(kKnobLarge),
         AnalogBodyRow::Knob<&AnalogNode::sub>("sub", 0.0f, 1.0f).Fmt("%.2f"),
         AnalogBodyRow::Knob<&AnalogNode::noise>("noise", 0.0f, 1.0f).Fmt("%.2f"),
      };
      const AnalogBodyRow kAnalogBodyRows4[] = {
         AnalogBodyRow::Knob<&AnalogNode::drive>("drive", 0.0f, 1.0f).Fmt("%.2f"),
         AnalogBodyRow::Knob<&AnalogNode::keyTrack>("key track", 0.0f, 1.0f).Fmt("%.2f"),
      };
   }

   void DrawAnalogBody(GraphNode& gn, AnalogNode* n)
   {
      const bool noteDriven = n->noteInput.GetSource() != nullptr;
      const int voices = n->ActiveVoices();
      const auto& filterNames = AnalogFilterTypeList();
      const char* filterName = (n->filterType >= 0 && n->filterType < (int)filterNames.size())
                                  ? filterNames[n->filterType].c_str() : "off";

      char stat[96];
      if (noteDriven)
         snprintf(stat, sizeof(stat), "%s  -  %d voice%s", filterName, voices, voices == 1 ? "" : "s");
      else
         snprintf(stat, sizeof(stat), "%s  -  free run %s", filterName, UiFmt::Hz(n->freq).c);

      BeginAudioBody(gn.index, gn.category, kAudioNodeWidth, stat);

      const auto& waveList = AnalogWaveformList();

      // Oscillator section
      BeginAudioSection("oscillator");
      // Tuning header per oscillator, laid out like the Oscillator/Wavetable
      // header: wave dropdown, fine slider, octave and semitone dropdowns.
      // oct/semi stay floats in the node (saved patches, modulation, DSP), so
      // the dropdowns round on write; the semi list spans the full stored
      // -24..+24 so no saved value falls off the end of it.
      static const std::vector<std::string> semiNames24 = [] {
         std::vector<std::string> v;
         for (int i = -24; i <= 24; i++)
         {
            char b[16];
            snprintf(b, sizeof(b), "semi %s", UiFmt::SInt(i).c);
            v.push_back(b);
         }
         return v;
      }();
      auto tuningHeader = [&](const char* idBase, int& wave, float& fine, float& semi, float& oct) {
         // Discrete pins are keyed by these id strings, not the ImGui ID
         // stack, so each oscillator needs its own.
         const std::string waveId = std::string("wave") + idBase, octId = std::string("oct") + idBase,
                           semiId = std::string("semi") + idBase;
         const float w = gAudioContentW;
         const float x0 = gAudioContentX;
         const float y = ImGui::GetCursorScreenPos().y;
         const float gap = tok::space_1_25;
         const float octW = kTuneOctW, semiW = kTuneSemiW, fineW = kTuneFineW;
         const float waveW = std::max(tok::audio_node_wave_w_min, w - octW - semiW - fineW - gap * tok::audio_node_analog_body_ratio);
         ImGui::PushID(idBase);
         ImGui::SetCursorScreenPos(ImVec2(x0, y));
         AudioBareDropdown(waveId.c_str(), waveList, wave, [&wave](int i) { PushUndoCheckpoint(); wave = i; }, waveW);
         ImGui::SetCursorScreenPos(ImVec2(x0 + waveW + gap, y));
         AudioSlider("fine", &fine, params::audio_node::fine_lo, params::audio_node::fine_hi, "%.1f c", fineW);
         ImGui::SetCursorScreenPos(ImVec2(x0 + w - octW - semiW - gap, y));
         AudioBareDropdown(octId.c_str(), OctaveNames(), std::clamp((int)std::lround(oct), params::audio_node::octave_lo, params::audio_node::octave_hi) - params::audio_node::octave_lo,
                           [&oct](int i) { PushUndoCheckpoint(); oct = (float)(i + params::audio_node::octave_lo); }, octW);
         ImGui::SetCursorScreenPos(ImVec2(x0 + w - semiW, y));
         AudioBareDropdown(semiId.c_str(), semiNames24, std::clamp((int)std::lround(semi), params::audio_node::semi_lo, params::audio_node::semi_hi) - params::audio_node::semi_lo,
                           [&semi](int i) { PushUndoCheckpoint(); semi = (float)(i + params::audio_node::semi_lo); }, semiW);
         ImGui::PopID();
         ImGui::SetCursorScreenPos(ImVec2(x0, y));
         Ui::Claim(ImVec2(w, ImGui::GetFrameHeight()));
         Ui::Spacer(Ui::Space::S1);
      };
      tuningHeader("1", n->wave1, n->fine1, n->semi1, n->oct1);
      tuningHeader("2", n->wave2, n->fine2, n->semi2, n->oct2);
      {
         // Row 3: Osc 1 Vol, Osc 2 Vol, Sync & Analog switches
         AudioKnobRow row(tok::audio_node_analog_body_audio_knob_row_layout);
         Ui::DrawKnobs(row, n, kAnalogBodyRows1);
         row.End();
      }
      {
         // Row 4: pw, voices, spread, fm
         AudioKnobRow row(tok::audio_node_analog_body_audio_knob_row_layout);
         Ui::DrawKnobs(row, n, kAnalogBodyRows2);
         Ui::BeginDisabled((n->voices < 1.5f) && !gParamRegisterOnly);
         Ui::DrawKnob(row, n, AnalogBodyRow::Knob<&AnalogNode::spread>("spread", 0.0f, 1.0f).Fmt("%.2f"));
         Ui::EndDisabled();
         Ui::DrawKnob(row, n, AnalogBodyRow::Knob<&AnalogNode::fm>("fm", 0.0f, 1.0f).Fmt("%.2f").Size(kKnobLarge));
         row.End();
      }
      {
         // Row 5: detune, mix (default 50%), sub, noise
         AudioKnobRow row(tok::audio_node_analog_body_audio_knob_row_layout);
         Ui::DrawKnobs(row, n, kAnalogBodyRows3);
         row.End();
      }
      EndAudioSection();

      Ui::Spacer(Ui::Space::S0_5);

      // Filter section
      BeginAudioSection("filter");
      {
         const bool filterOff = (n->filterType == kAFilterOff);
         AudioKnobRow row(tok::audio_node_analog_body_audio_knob_row_layout, kKnobLarge, ImGui::GetFrameHeight() + tok::space_1_25);
         gPendingSrcAddr = &n->filterType;
         row.DropdownKnob("analogFlt", filterNames, n->filterType,
                          [n](int i) { PushUndoCheckpoint(); n->filterType = i; },
                          "filter", &n->cutoff, params::Analog::cutoff_lo, params::Analog::cutoff_hi, "%.0f Hz", filterOff, kKnobLarge, true);
         Ui::BeginDisabled((filterOff) && !gParamRegisterOnly);
         Ui::DrawKnob(row, n, AnalogBodyRow::Knob<&AnalogNode::resonance>("reso", 0.0f, 1.0f).Fmt("%.2f").Size(kKnobLarge));
         Ui::EndDisabled();
         Ui::DrawKnobs(row, n, kAnalogBodyRows4);
         row.End();
      }
      EndAudioSection();

      Ui::Spacer(Ui::Space::S0_5);

      // Envelope section (interactive ADSR curve panel with parameter sliders)
      ImGui::PushID("amp");
      DrawEnvelopePanel("amp envelope  -  drag the handles", "##analogAmpEnv", &n->attack,
                        &n->decay, &n->sustain, &n->release, nullptr, 0.0f, 0.0f, nullptr,
                        tok::Role(tok::col::accent_alt, tok::audio_node_envelope_alpha));
      ImGui::PopID();

      Ui::Spacer(Ui::Space::S0_5);

      // Output section
      BeginAudioSection("output");
      {
         AudioKnobRow row(tok::audio_node_analog_body_audio_knob_row_layout);
         if (noteDriven)
            Ui::BeginDisabled();
         Ui::DrawKnob(row, n, AnalogBodyRow::Knob<&AnalogNode::freq>("freq", params::Analog::freq_lo, params::Analog::freq_hi).Fmt("%.0f Hz").Size(kKnobLarge));
         if (noteDriven)
            Ui::EndDisabled();
         Ui::DrawKnob(row, n, AnalogBodyRow::Knob<&AnalogNode::volume>("volume", 0.0f, 1.0f).Fmt("%.2f").Size(kKnobLarge));
         row.Knob("glide", &n->glide, params::Analog::glide_lo, params::Analog::glide_hi, "%.2f s", kKnobSmall, false, false, AudioWidgetStyle::KnobSkewGlide150);
         Ui::DrawKnob(row, n, AnalogBodyRow::Knob<&AnalogNode::pitchBend>("bend", params::Analog::pitch_bend_lo, params::Analog::pitch_bend_hi).Fmt("%+.2f st"));
         row.End();
      }
      EndAudioSection();

      EndAudioBody();
   }


   // Dispatch for anything IsAudioBodyNode() accepts. Called from the
   // node-body loop's DrawPreview-replacement chain; audio nodes have no
   // image to preview, so this entirely replaces DrawPreview +
   // DrawXxxParams for them rather than sitting alongside either.
   void DrawAudioNodeBody(GraphNode& gn)
   {
      if (auto* n = dynamic_cast<OscillatorNode*>(gn.node.get()))
         DrawOscillatorBody(gn, n);
      else if (auto* n = dynamic_cast<WavetableNode*>(gn.node.get()))
         DrawWavetableBody(gn, n);
      else if (auto* n = dynamic_cast<AnalogNode*>(gn.node.get()))
         DrawAnalogBody(gn, n);
      else if (auto* n = dynamic_cast<WaveTerrainNode*>(gn.node.get()))
         DrawWaveTerrainBody(gn, n);
      else if (auto* n = dynamic_cast<EquationNode*>(gn.node.get()))
         DrawEquationBody(gn, n);
      else if (auto* n = dynamic_cast<ImageSpectralSynthNode*>(gn.node.get()))
         DrawImageSpectralSynthBody(gn, n);
      else if (auto* n = dynamic_cast<MetallicNode*>(gn.node.get()))
         DrawMetallicBody(gn, n);
      else if (auto* n = dynamic_cast<FMNode*>(gn.node.get()))
         DrawFMBody(gn, n);
      else if (auto* n = dynamic_cast<PartialsNode*>(gn.node.get()))
         DrawPartialsBody(gn, n);
      else if (auto* n = dynamic_cast<StringNode*>(gn.node.get()))
         DrawStringBody(gn, n);
      else if (auto* n = dynamic_cast<WindNode*>(gn.node.get()))
         DrawWindBody(gn, n);
      else if (auto* n = dynamic_cast<PianoNode*>(gn.node.get()))
         DrawPianoBody(gn, n);
      else if (auto* n = dynamic_cast<MembraneNode*>(gn.node.get()))
         DrawMembraneBody(gn, n);
      else if (auto* n = dynamic_cast<CymbalNode*>(gn.node.get()))
         DrawCymbalBody(gn, n);
      else if (auto* n = dynamic_cast<AudioPluginNode*>(gn.node.get()))
         DrawPluginBody(gn, n);
      else if (auto* n = dynamic_cast<GenerateSamplesNode*>(gn.node.get()))
         DrawGenerateSamplesBody(gn, n); // before Sampler: it is one
      else if (auto* n = dynamic_cast<SamplerNode*>(gn.node.get()))
         DrawSamplerBody(gn, n);
      else if (auto* n = dynamic_cast<SlicerNode*>(gn.node.get()))
         DrawSlicerBody(gn, n);
      else if (auto* n = dynamic_cast<PaulStretchNode*>(gn.node.get()))
         DrawPaulStretchBody(gn, n);
      else if (auto* n = dynamic_cast<MolderNode*>(gn.node.get()))
         DrawMolderBody(gn, n);
      else if (auto* n = dynamic_cast<GrainMolderNode*>(gn.node.get()))
         DrawGrainMolderBody(gn, n);
      else if (auto* n = dynamic_cast<GranularNode*>(gn.node.get()))
         DrawGranularBody(gn, n);
      else if (auto* n = dynamic_cast<DrumSequencerNode*>(gn.node.get()))
         DrawDrumSequencerBody(gn, n);
      else if (auto* n = dynamic_cast<MpcNode*>(gn.node.get()))
         DrawMpcBody(gn, n);
      else if (auto* n = dynamic_cast<VmpcNode*>(gn.node.get()))
         DrawVmpcBody(gn, n);
      else if (auto* n = dynamic_cast<LooperNode*>(gn.node.get()))
         DrawLooperBody(gn, n);
      else if (auto* n = dynamic_cast<GainNode*>(gn.node.get()))
         DrawGainBody(gn, n);
      else if (auto* n = dynamic_cast<AudioFeedbackNode*>(gn.node.get()))
         DrawAudioFeedbackBody(gn, n);
      else if (auto* n = dynamic_cast<AudioMeterNode*>(gn.node.get()))
         DrawAudioMeterBody(gn, n);
      else if (auto* n = dynamic_cast<MixerNode*>(gn.node.get()))
         DrawMixerBody(gn, n);
      else if (auto* n = dynamic_cast<SpatialMixerNode*>(gn.node.get()))
         DrawSpatialMixerBody(gn, n);
      else if (auto* n = dynamic_cast<SplitterNode*>(gn.node.get()))
         DrawSplitterBody(gn, n);
      else if (auto* n = dynamic_cast<BlendAudioNode*>(gn.node.get()))
         DrawBlendAudioBody(gn, n);
      else if (auto* n = dynamic_cast<AudioInputNode*>(gn.node.get()))
         DrawAudioInBody(gn, n);
      else if (auto* n = dynamic_cast<AudioOutputNode*>(gn.node.get()))
         DrawAudioOutBody(gn, n);
      else if (auto* n = dynamic_cast<MidiNotesNode*>(gn.node.get()))
         DrawMidiNotesBody(gn, n);
      else if (auto* n = dynamic_cast<KeyboardNode*>(gn.node.get()))
         DrawKeyboardBody(gn, n);
      else if (auto* n = dynamic_cast<NoteFilterNode*>(gn.node.get()))
         DrawNoteFilterBody(gn, n);
      else if (auto* n = dynamic_cast<NoteTransposeNode*>(gn.node.get()))
         DrawNoteTransposeBody(gn, n);
      else if (auto* n = dynamic_cast<PitchBendNode*>(gn.node.get()))
         DrawPitchBendBody(gn, n);
      else if (auto* n = dynamic_cast<VelocityCurveNode*>(gn.node.get()))
         DrawVelocityCurveBody(gn, n);
      else if (auto* n = dynamic_cast<GateNode*>(gn.node.get()))
         DrawGateBody(gn, n);
      else if (auto* n = dynamic_cast<HumanizerNode*>(gn.node.get()))
         DrawHumanizerBody(gn, n);
      else if (auto* n = dynamic_cast<QuantizerNode*>(gn.node.get()))
         DrawQuantizerBody(gn, n);
      else if (auto* n = dynamic_cast<GlideNode*>(gn.node.get()))
         DrawGlideBody(gn, n);
      else if (auto* n = dynamic_cast<VibratoNode*>(gn.node.get()))
         DrawVibratoBody(gn, n);
      else if (auto* n = dynamic_cast<NoteEchoNode*>(gn.node.get()))
         DrawNoteEchoBody(gn, n);
      else if (auto* n = dynamic_cast<PredictiveNotesNode*>(gn.node.get()))
         DrawPredictiveNotesBody(gn, n);
      else if (auto* n = dynamic_cast<PredictiveQuantizeNode*>(gn.node.get()))
         DrawPredictiveQuantizeBody(gn, n);
      else if (auto* n = dynamic_cast<PredictiveVelocityNode*>(gn.node.get()))
         DrawPredictiveVelocityBody(gn, n);
      else if (auto* n = dynamic_cast<PredictiveRhythmNode*>(gn.node.get()))
         DrawPredictiveRhythmBody(gn, n);
      else if (auto* n = dynamic_cast<NoteRouterNode*>(gn.node.get()))
         DrawNoteRouterBody(gn, n);
      else if (auto* n = dynamic_cast<NoteMergeNode*>(gn.node.get()))
         DrawNoteMergeBody(gn, n);
      else if (auto* n = dynamic_cast<NoteSwitcherNode*>(gn.node.get()))
         DrawNoteSwitcherBody(gn, n);
      else if (auto* n = dynamic_cast<ArpeggiatorNode*>(gn.node.get()))
         DrawArpeggiatorBody(gn, n);
      else if (auto* n = dynamic_cast<NoteSequencerNode*>(gn.node.get()))
         DrawNoteSequencerBody(gn, n);
      else if (auto* n = dynamic_cast<RandomNoteGeneratorNode*>(gn.node.get()))
         DrawRandomNoteGeneratorBody(gn, n);
      else if (auto* n = dynamic_cast<MidiFileNode*>(gn.node.get()))
         DrawMidiFileBody(gn, n);
      else if (auto* n = dynamic_cast<PianoRollNode*>(gn.node.get()))
         DrawPianoRollBody(gn, n);
      else if (auto* n = dynamic_cast<ChorderNode*>(gn.node.get()))
         DrawChorderBody(gn, n);
      else if (auto* n = dynamic_cast<NoteStackNode*>(gn.node.get()))
         DrawNoteStackBody(gn, n);
      else if (auto* n = dynamic_cast<NoteCapturerNode*>(gn.node.get()))
         DrawNoteCapturerBody(gn, n);
      else if (auto* n = dynamic_cast<BouncingBallsNode*>(gn.node.get()))
         DrawBouncingBallsBody(gn, n);
      else if (auto* n = dynamic_cast<NoteStrumNode*>(gn.node.get()))
         DrawStrumBody(gn, n);
      else if (auto* n = dynamic_cast<AudioToCVNode*>(gn.node.get()))
         DrawAudioToCVBody(gn, n);
      else if (auto* n = dynamic_cast<EnvelopeNode*>(gn.node.get()))
         DrawEnvelopeBody(gn, n);
      else if (auto* n = dynamic_cast<AudioEffectNode*>(gn.node.get()))
      {
         // Every EffectDefs.cpp entry shares this one C++ class (§0.4), so
         // this dispatches a second time on which effect it actually is -
         // the same reason DrawAudioNodeBody itself exists one level up.
         // Dispatched by EffectDef::visualizerId (set once per table entry
         // in EffectDefs.cpp), not by a second string comparison against
         // Def().name - a name ladder is exactly what would turn into a
         // seven-way chain as the remaining P3c effects land.
         switch (n->Def().visualizerId)
         {
         case EffectVisualizerId::kFilterResponse:
            DrawAudioFilterBody(gn, n);
            break;
         case EffectVisualizerId::kEqCurve:
            DrawEqBody(gn, n);
            break;
         case EffectVisualizerId::kDynamicsTransfer:
            DrawDynamicsBody(gn, n);
            break;
         case EffectVisualizerId::kLimiterMeter:
            DrawLimiterBody(gn, n);
            break;
         case EffectVisualizerId::kDelayTaps:
            DrawDelayBody(gn, n);
            break;
         case EffectVisualizerId::kReverbDecay:
            DrawReverbBody(gn, n);
            break;
         case EffectVisualizerId::kDriveCurve:
            DrawDriveBody(gn, n);
            break;
         case EffectVisualizerId::kSaturatorCurves:
            DrawSaturatorBody(gn, n);
            break;
         case EffectVisualizerId::kStereoGoniometer:
            DrawStereoBody(gn, n);
            break;
         case EffectVisualizerId::kPitchShiftDisplay:
            DrawPitchShiftBody(gn, n);
            break;
         case EffectVisualizerId::kChorusScatter:
            DrawChorusBody(gn, n);
            break;
         case EffectVisualizerId::kFlangerScatter:
            DrawFlangerBody(gn, n);
            break;
         case EffectVisualizerId::kPhaserScatter:
            DrawPhaserBody(gn, n);
            break;
         case EffectVisualizerId::kBitcrushWave:
            DrawBitcrushBody(gn, n);
            break;
         case EffectVisualizerId::kTransientEnvelope:
            DrawTransientShaperBody(gn, n);
            break;
         case EffectVisualizerId::kStutterGrid:
            DrawStutterBody(gn, n);
            break;
         case EffectVisualizerId::kRingModWave:
            DrawRingModBody(gn, n);
            break;
         case EffectVisualizerId::kFrequencyShiftSpectrum:
            DrawFrequencyShifterBody(gn, n);
            break;
         case EffectVisualizerId::kTremoloWave:
            DrawTremoloBody(gn, n);
            break;
         case EffectVisualizerId::kFormantVowel:
            DrawFormantFilterBody(gn, n);
            break;
         case EffectVisualizerId::kWavetableShaperCurve:
            DrawWavetableShaperBody(gn, n);
            break;
         case EffectVisualizerId::kResonatorBankSpectrum:
            DrawResonatorBankBody(gn, n);
            break;
         case EffectVisualizerId::kCycleShaperWave:
            DrawCycleShaperBody(gn, n);
            break;
         case EffectVisualizerId::kSpecBlurSpectrum:
            DrawSpecBlurBody(gn, n);
            break;
         case EffectVisualizerId::kKeySnapScale:
            DrawKeySnapBody(gn, n);
            break;
         case EffectVisualizerId::kSpectrumSlide:
            DrawSpectrumSlideBody(gn, n);
            break;
         case EffectVisualizerId::kShapeResonator:
            DrawShapeResonatorBody(gn, n);
            break;
         case EffectVisualizerId::kConvolutionSpace:
            DrawConvolutionReverbBody(gn, n);
            break;
         default:
            break;
         }
      }
   }
}
