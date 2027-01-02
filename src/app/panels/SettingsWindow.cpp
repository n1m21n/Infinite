// Settings window (moved verbatim from main.cpp).
#include "app/ui/design/components/FloatingWindow.h"
#include "app/graph/NodeParams.h"
#include "app/ui/design/components/ListRow.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/components/PanelKit.h"
#include "app/ui/design/components/Tip.h"
#include <algorithm>
#include "app/graph/LearningLog.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/ui/design/components/FieldWell.h"
#include "app/ui/design/GlyphDraw.h"
#include "app/ui/design/TokenColors.h"
#include "app/AppShared.h"
#include "core/Transport.h"
#include "core/gl3.h"
#include "app/ui/design/components/CodeBlock.h"
#include "app/ui/design/components/CheckBox.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/components/LibraryParts.h"
#include "app/ui/design/components/SettingsParts.h"
#include "app/ui/design/UiFmt.h"
#include "app/ui/design/UiScope.h"
#include "app/selftest/UiAudit.h"

namespace app
{
   void DrawPluginScanControls(bool foldersOpen); // LibraryPanels.cpp
   void DrawPluginManagerList();
   void DrawCliSetupSection();     // CliSetupSection.cpp
   void DrawDawPluginSection();    // DawPluginSection.cpp

   namespace
   {
      int sJumpTab = -1;
      struct Place
      {
         const char* name;
         int tab;
         const char* section; // nullptr = the top of the page
      };
      // Every page and every section of Settings, by a short name: `open:settings/midi` in a chat reply,
      // `infinite panel settings/midi` from the Terminal.
      const Place kPlaces[] = {
         { "appearance", 0, nullptr }, { "theme", 0, "Theme Preset & Palette" }, { "node-colors", 0, "Node Module Category Colors" },
         { "cable-colors", 0, "Cable Category Colors" }, { "cards", 0, "Node Card Styling" }, { "display", 0, "Display" },
         { "backdrop", 0, "Transparency Backdrop" }, { "canvas", 1, nullptr }, { "grid", 1, "Grid & Canvas" },
         { "node-icons", 1, "Node icons" }, { "minimap", 1, "Minimap" }, { "cables", 1, "Cable Visibility" }, { "audio", 2, nullptr },
         { "devices", 2, "Audio Devices & Format" }, { "midi", 2, "MIDI Inputs" }, { "general", 3, nullptr },
         { "autosave", 3, "Autosave" }, { "performance", 3, "Performance & Rendering" }, { "movement-log", 3, "Movement Log" },
         { "learning", 3, "Learning" }, { "diagnostics", 3, "Diagnostics" }, { "updates", 3, "Application & Updates" }, { "daw-plugin", 9, nullptr }, { "daw-sync", 9, nullptr },
         { "field", 4, nullptr }, { "globals", 5, nullptr }, { "extensions", 6, nullptr }, { "plugins", 7, nullptr },
         { "agents", 8, nullptr }, { "terminal", 8, nullptr }, { "3d-view", 10, nullptr },
      };
   }

   std::vector<std::string> SettingsPlaces()
   {
      std::vector<std::string> out;
      for (const Place& p : kPlaces)
         out.push_back(p.name);
      return out;
   }

   bool OpenSettingsAt(const std::string& place)
   {
      for (const Place& p : kPlaces)
         if (place == p.name)
         {
            gSettingsOpen = true;
            sJumpTab = p.tab;
            FormParts::gScrollToSection = p.section ? T(p.section) : "";
            ImGui::SetWindowFocus(L("Settings"));
            return true;
         }
      return false;
   }

   void DrawSettingsWindow(bool* open)
   {
      // No SetNextWindowPos meant this took ImGui's default cascade position
      // for a first-time window, which lands high enough to crowd the menu
      // bar it was just opened from. Centering it on first appearance - same
      // convention as the Unsaved Changes / Recover Autosave modals below -
      // gives it consistent breathing room on every screen size instead of a
      // fixed offset that would be wrong on a small display.
      // Cards reach SectionCard::kPad into the window padding, so 16 leaves an 8 pt margin to the window edge on every side.
      // The title starts where the tab labels start (window pad + kNavInset), so "Settings" sits over "Appearance".
      constexpr float kNavInset = tok::space_2;
      FloatingWindow::Spec spec;
      spec.size = ImVec2(tok::settings_window_x, tok::settings_window_y);
      spec.placeCond = ImGuiCond_Appearing;
      spec.titleInset = kNavInset;
      const bool settingsVisible = FloatingWindow::Begin(L("Settings"), open, spec);
      if (!settingsVisible)
      {
         FloatingWindow::End();
         return;
      }

      // Vertical section list on the left, the selected section's cards in a scrolling pane on the right.
      static int sTab = 0;
      static const char* const kTabs[] = { I18N_KEY("Appearance"), I18N_KEY("Canvas & Workspace"), I18N_KEY("Audio"),
                                           I18N_KEY("General & Performance"), I18N_KEY("Field Language"),
                                           I18N_KEY("Expression Globals"), I18N_KEY("Extensions"), I18N_KEY("Plugins"),
                                           I18N_KEY("Agents & Terminal"), I18N_KEY("Infinite as VST3/AU"),
                                           I18N_KEY("3D View"), I18N_KEY("Keys") };
      constexpr int kTabCount = (int)(sizeof(kTabs) / sizeof(kTabs[0]));
      // Review hook: INFINITE_OPENPANELS=...settingsgeneral opens General & Performance first (design review shots).
      static bool sTabPicked = false;
      if (!sTabPicked)
      {
         sTabPicked = true;
         const char* o = getenv("INFINITE_OPENPANELS");
         if (o && strstr(o, "settingsgeneral"))
            sTab = 3;
         if (o && strstr(o, "settingsplugins"))
            sTab = 7;
         if (o && strstr(o, "settingsfield"))
            sTab = 4;
         if (o && strstr(o, "settingsglobals"))
            sTab = 5;
         if (o && strstr(o, "settingsterminal"))
            sTab = 8;
         if (o && strstr(o, "settingsdaw"))
            sTab = 9;
         // "settingstab=N": any tab by index, so the manuals can shoot every page.
         if (const char* st = o ? strstr(o, "settingstab=") : nullptr)
            sTab = std::clamp(atoi(st + 12), 0, kTabCount - 1);
         // "settingsplace=midi": a deep link, as a chat button opens it.
         if (const char* sp = o ? strstr(o, "settingsplace=") : nullptr)
            OpenSettingsAt(std::string(sp + 14, strcspn(sp + 14, ",")));
      }
      if (sJumpTab >= 0)
      {
         sTab = std::clamp(sJumpTab, 0, kTabCount - 1);
         sJumpTab = -1;
      }
      // As wide as the longest section name in the current language, with the label inset on both sides.
      float navW = 0.0f;
      for (const char* tab : kTabs)
         navW = std::max(navW, ImGui::CalcTextSize(T(tab)).x);
      navW += kNavInset * tok::settings_nav_w_ratio;
      ImGui::BeginChild("##SettingsNav", ImVec2(navW, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
      // The tab list starts level with the first card's well; a little air between tabs.
      SectionCard::AlignWithFirstWell();
      const ImVec2 oldItemSpacing = ImGui::GetStyle().ItemSpacing;
      ImGui::GetStyle().ItemSpacing = ImVec2(0.0f, tok::row_gap);  // tabs on the same 24 + 3 pitch as the setting rows
      // Inside a DAW: the host owns audio and MIDI devices, there is no plugin hosting and no shell, so the Audio,
      // Plugins and Agents & Terminal tabs go.
      auto hiddenInDaw = [](int tab) { return Platform::PluginModeActive() && (tab == 2 || tab == 7 || tab == 8); };
      if (hiddenInDaw(sTab))
         sTab = 0;
      for (int i = 0; i < kTabCount; i++)
      {
         if (hiddenInDaw(i))
            continue;
         const bool sel = (i == sTab);
         const float h = ImGui::GetFrameHeight();
         const ImVec2 p = ImGui::GetCursorScreenPos();
         const float w = Ui::AvailW();
         ImGui::PushID(i);
         if (UiInteract::Hit("##tab", ImVec2(w, h)))
            sTab = i;
         if (sel)
            UiAudit::NoteOn();   // the open page: a click on it rightly changes nothing
         ImGui::PopID();
         const bool hov = ImGui::IsItemHovered();
         // drawn text, not a widget label: L() would add the "###id" part
         SettingsParts::NavTab(ImGui::GetWindowDrawList(), p, w, h, kNavInset, sel, hov, T(kTabs[i]));
      }
      ImGui::GetStyle().ItemSpacing = oldItemSpacing;
      EndChildSafe();
      {
         // The section list sits in its own well, the same one the cards use, kPad outside the tiles all round.
         const ImVec2 navMin = ImGui::GetItemRectMin(), navMax = ImGui::GetItemRectMax();
         constexpr float pad = SectionCard::kPad;
         const ImVec2 a(navMin.x - pad, navMin.y + SectionCard::FirstWellTop()), b(navMax.x + pad, navMax.y - pad);
         SectionCard::Well(a, b);
      }
      FormParts::Inline(0.0f, ImGui::GetStyle().ItemSpacing.x + SectionCard::kPad * tok::settings_window_ratio);   // nav well, a gap, then the card column
      const ImVec2 oldWindowPadding = ImGui::GetStyle().WindowPadding;
      ImGui::GetStyle().WindowPadding = ImVec2(tok::space_4, 0.0f);
      ImGui::BeginChild("##SettingsBody", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
      ImGui::GetStyle().WindowPadding = oldWindowPadding;
      SectionCard::BeginWindow();
      {
         // 1. Appearance Tab
         if (sTab == 0)
         {
            const bool isLight = CategoryColors::IsThemeLight();
            ImGui::Spacing();
            FormParts::Section(T("Theme Preset & Palette"));

            const std::vector<std::string>& presets = CategoryColors::PresetNames();
            const int currentPreset = CategoryColors::CurrentPreset();

            // Small fingerprint swatches (panel/text/accent) let a user tell
            // "Nord" from "Nord Light" from "Dracula" apart without needing
            // to already know what each preset looks like. The border color
            // is chosen from the *live* theme's polarity (not the swatch's
            // own color) so a near-white swatch stays legible against a
            // near-white active-theme popup, and a near-black swatch stays
            // legible against a near-black one.
            auto drawThemeSwatches = [&](ImVec2 pos, float sz, float gap, const CategoryColors::UiTheme& t) {
               ImDrawList* dl = ImGui::GetWindowDrawList();
               const CategoryColors::Color swatchCols[3] = { t.panelBg, t.text, t.accent };
               for (int s = 0; s < 3; s++)
               {
                  ImVec2 p0(pos.x + s * (sz + gap), pos.y);
                  ImVec2 p1(p0.x + sz, p0.y + sz);
                  const CategoryColors::Color& c = swatchCols[s];
                  const ImVec2 mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);   // filled circle, like the Clip Settings Color Tint
                  SettingsParts::Swatch(dl, mid, sz, ImVec4(c.r, c.g, c.b, 1.0f));
               }
            };

            const float kSwatchSz = tok::settings_swatch_sz;
            const float kSwatchGap = tok::space_1;
            const float kSwatchStripW = tok::settings_swatch_strip_w_ratio * kSwatchSz + tok::settings_theme_preset_palette_swatch_strip_w * kSwatchGap;

            static float sHeaderSwatchX = 0.0f;   // the list's swatches line up under the header swatch beside the combo (set last frame)
            if (FormParts::BeginCombo(L("Preset"), presets[currentPreset].c_str(), 240.0f))
            {
               for (int i = 0; i < (int)presets.size(); i++)
               {
                  const bool selected = (currentPreset == i);
                  if (MenuParts::Choice(presets[i].c_str(), selected))
                  {
                     CategoryColors::SetPreset(i);
                     ApplyTheme();
                  }
                  const ImVec2 rMin = ImGui::GetItemRectMin();
                  const ImVec2 rMax = ImGui::GetItemRectMax();
                  const float y = rMin.y + (rMax.y - rMin.y - kSwatchSz) * 0.5f;
                  // One column for every row: from the popup's content edge, not from each row's own rect (the selected row differs).
                  const float x = sHeaderSwatchX > 0.0f ? sHeaderSwatchX : ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - tok::space_2 - kSwatchStripW;
                  drawThemeSwatches(ImVec2(x, y), kSwatchSz, kSwatchGap, CategoryColors::UiThemeForPreset(i));
               }
               FormParts::EndCombo();
            }
            FormParts::Inline();
            // Fingerprint swatch for the currently-selected preset, so the
            // tab reads at a glance even before opening the dropdown.
            {
               const ImVec2 cursor = ImGui::GetCursorScreenPos();
               sHeaderSwatchX = cursor.x;
               const float rowH = ImGui::GetFrameHeight();
               const float y = cursor.y + (rowH - kSwatchSz) * 0.5f;
               drawThemeSwatches(ImVec2(cursor.x, y), kSwatchSz, kSwatchGap, CategoryColors::UiThemeForPreset(currentPreset));
               Ui::Claim(ImVec2(kSwatchStripW, rowH));
            }
            Ui::FormSkipLabel();
            if (FormParts::Button(L("Reset to Defaults")))
            {
               CategoryColors::ResetAllAppearanceBoth();
               ApplyTheme();
            }
            ImGui::Spacing();

            // Node Module Category Colors
            FormParts::Section(T("Node Module Category Colors"));
            const std::vector<std::string>& catNames = CategoryColors::CategoryNames();
            if (ListRow::BeginTable("CatColorsTbl", tok::settings_window_begin_table_layout, ImGuiTableFlags_None))
            {
               ImGui::TableSetupColumn("Col1", ImGuiTableColumnFlags_WidthStretch);
               ImGui::TableSetupColumn("Col2", ImGuiTableColumnFlags_WidthStretch);
               for (size_t i = 0; i < catNames.size(); i++)
               {
                  ImGui::TableNextColumn();
                  const std::string& cat = catNames[i];
                  const CategoryColors::Color& col = CategoryColors::ColorFor(cat);
                  float c[3] = { col.r, col.g, col.b };
                  char pickerId[64];
                  snprintf(pickerId, sizeof(pickerId), "##catcol_%s", cat.c_str());
                  if (FormParts::ColorDot(pickerId, c))
                  {
                     CategoryColors::SetCategoryColor(cat, { c[0], c[1], c[2] }, isLight, false);
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     CategoryColors::SaveAppearanceOverrides();
                  }
                  FormParts::Inline(0.0f, tok::settings_window_inline_layout);
                  ImGui::TextUnformatted(cat.c_str());
               }
               ImGui::EndTable();
            }

            ImGui::Spacing();
            // Cable Category Colors
            FormParts::Section(T("Cable Category Colors"));
            const std::vector<std::string>& cableNames = CategoryColors::CableTypeNames();
            if (ListRow::BeginTable("CableColorsTbl", tok::settings_window_begin_table_layout, ImGuiTableFlags_None))
            {
               ImGui::TableSetupColumn("Col1", ImGuiTableColumnFlags_WidthStretch);
               ImGui::TableSetupColumn("Col2", ImGuiTableColumnFlags_WidthStretch);
               for (int i = 0; i < (int)CategoryColors::CableType::Count; i++)
               {
                  ImGui::TableNextColumn();
                  auto type = (CategoryColors::CableType)i;
                  const CategoryColors::Color& col = CategoryColors::CableColorFor(type);
                  float c[3] = { col.r, col.g, col.b };
                  char pickerId[64];
                  snprintf(pickerId, sizeof(pickerId), "##cablecol_%d", i);
                  if (FormParts::ColorDot(pickerId, c))
                  {
                     CategoryColors::SetCableColor(type, { c[0], c[1], c[2] }, isLight, false);
                  }
                  if (ImGui::IsItemDeactivatedAfterEdit())
                  {
                     CategoryColors::SaveAppearanceOverrides();
                  }
                  FormParts::Inline(0.0f, tok::settings_window_inline_layout);
                  ImGui::TextUnformatted(cableNames[i].c_str());
               }
               ImGui::EndTable();
            }

            ImGui::Spacing();
            // Node Card Styling
            FormParts::Section(T("Node Card Styling"));
            float opacity = CategoryColors::GetNodeOpacity();
            if (FormParts::SliderFloat(L("Node Opacity"), &opacity, params::settings::opacity_lo, params::settings::opacity_hi, UiFmt::Spec::F2, ImGuiSliderFlags_AlwaysClamp))
            {
               CategoryColors::SetNodeOpacity(opacity, isLight, false);
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
               CategoryColors::SaveAppearanceOverrides();
            }

            float rounding = CategoryColors::GetNodeRounding();
            if (FormParts::SliderFloat(L("Node Corner Radius"), &rounding, params::settings::rounding_lo, params::settings::rounding_hi, UiFmt::Px, 0, ImGuiSliderFlags_AlwaysClamp))
            {
               CategoryColors::SetNodeRounding(rounding, false);
               ApplyTheme();
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
               CategoryColors::SaveAppearanceOverrides();
            }

            float tintWeight = CategoryColors::GetTintWeight();
            if (FormParts::SliderFloat(L("Tint"), &tintWeight, params::settings::tint_weight_lo, params::settings::tint_weight_hi, UiFmt::Spec::F2, ImGuiSliderFlags_AlwaysClamp))
            {
               CategoryColors::SetTintWeight(tintWeight, isLight, false);
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
               CategoryColors::SaveAppearanceOverrides();
            }

            ImGui::Spacing();
            FormParts::Section(T("Display"));
            float uiScale = CategoryColors::GetUiScale();
            if (FormParts::SliderFloat(L("UI Scale"), &uiScale, params::settings::ui_scale_lo, params::settings::ui_scale_hi, UiFmt::Spec::Ratio, ImGuiSliderFlags_AlwaysClamp))
            {
               CategoryColors::SetUiScale(uiScale, false);
            }
            // Applied on release, not per drag step: every rescale rebakes the font atlas, and
            // the slider itself would move under the cursor while being dragged.
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
               CategoryColors::SaveAppearanceOverrides();
               UiScale::RequestRescale();
            }
            {
               bool tips = CategoryColors::GetTooltips();
               if (FormParts::Switch(L("Help tooltips"), &tips))
                  CategoryColors::SetTooltips(tips);
            }
            {
               bool rm = CategoryColors::GetReduceMotion();
               if (FormParts::Switch(L("Reduce motion"), &rm))
                  CategoryColors::SetReduceMotion(rm);
               if (ImGui::IsItemHovered())
                  HelpTip("%s", L("Hover and toggle eases become instant. Nothing in the UI animates a value."));
            }

            {
               const std::string currentFont = CategoryColors::GetUiFont();
               const char* currentLabel = kInterfaceFonts[0].label;
               for (const InterfaceFont& f : kInterfaceFonts)
                  if (currentFont == f.id)
                     currentLabel = f.label;
               if (FormParts::BeginCombo(L("Interface font"), currentLabel))
               {
                  for (const InterfaceFont& f : kInterfaceFonts)
                  {
                     if (MenuParts::Choice(f.label, currentFont == f.id) && currentFont != f.id)
                     {
                        CategoryColors::SetUiFont(f.id); // saves
                        UiScale::RequestRescale();       // rebakes the atlas with the new face
                     }
                  }
                  FormParts::EndCombo();
               }
            }

            {
               // Native names in their own script, so a user who cannot read the current language
               // can still find theirs. Machine-drafted languages carry "(beta)" until reviewed.
               const std::string current = I18n::CurrentLanguage();
               auto labelOf = [](const I18n::Language& l) {
                  std::string s = l.nativeName;
                  if (l.beta)
                     s += " (beta)";
                  return s;
               };
               std::string currentLabel = "English";
               for (const I18n::Language& l : I18n::Languages())
                  if (current == l.code)
                     currentLabel = labelOf(l);
               if (FormParts::BeginCombo(L("Language"), currentLabel.c_str()))
               {
                  for (const I18n::Language& l : I18n::Languages())
                  {
                     const std::string label = labelOf(l) + "##lang_" + l.code;
                     if (MenuParts::Choice(label.c_str(), current == l.code) && current != l.code)
                     {
                        CategoryColors::SetLanguage(l.code); // saves
                        I18n::RequestLanguage(l.code);
                        UiScale::RequestRescale(); // applies the table and rebakes glyphs
                     }
                  }
                  FormParts::EndCombo();
               }
            }

            ImGui::Spacing();
            // Transparency Backdrop
            FormParts::Section(T("Transparency Backdrop"));
            const char* kBackdropStyles[] = { T("Checkerboard"), T("Solid Color") };
            int backdropStyle = gCheckerboardBackdrop ? 0 : 1;
            if (FormParts::BeginCombo(L("Preview Background"), kBackdropStyles[backdropStyle]))
            {
               for (int bi = 0; bi < 2; ++bi)
                  if (MenuParts::Choice(kBackdropStyles[bi], backdropStyle == bi))
                  {
                     gCheckerboardBackdrop = (bi == 0);
                     SaveGeneralSettings();
                  }
               FormParts::EndCombo();
            }

            SectionCard::End();
         }

         // 2. Canvas & Workspace Tab
         if (sTab == 1)
         {
            ImGui::Spacing();
            FormParts::Section(T("Grid & Canvas"));
            if (FormParts::Switch(L("Snap to grid"), &gSnapToGrid))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Show canvas grid"), &gShowCanvasGrid))
            {
               ApplyTheme();
               SaveWorkspaceSettings();
            }
            FormParts::SliderFloat(L("Grid size"), &gGridSnap, params::settings::grid_snap_lo, params::settings::grid_snap_hi, UiFmt::Px, 0);
            if (ImGui::IsItemDeactivatedAfterEdit())
               SaveWorkspaceSettings();
            FormParts::SliderFloat(L("Zoom sensitivity"), &gZoomSensitivity, params::settings::zoom_sensitivity_lo, params::settings::zoom_sensitivity_hi, UiFmt::Spec::F2);
            if (ImGui::IsItemDeactivatedAfterEdit())
               SaveWorkspaceSettings();

            ImGui::Spacing();
            FormParts::Section(T("Pen & trackpad"));
            if (FormParts::Switch(L("Scroll with Alt + right drag"), &gPointerEmulation))
               SaveWorkspaceSettings();
            ImGui::TextWrapped("%s", T("For a trackpad or pen with no scroll. Hold Alt and drag with the right button: up and down zoom and scroll like the wheel (up zooms in), left and right scroll sideways. Ctrl and Shift work as with the wheel."));
            ImGui::TextDisabled("%s", T("The Menu key or Shift+F10 opens the menu under the pointer, with this on or off."));

            ImGui::Spacing();
            FormParts::Section(T("Node icons"));
            if (FormParts::Switch(L("Show node icons"), &gNodeDockEnabled))
               SaveWorkspaceSettings();
            if (gNodeDockEnabled && FormParts::Switch(L("Show node previews"), &gNodeDockPreviews))
               SaveWorkspaceSettings();
            if (gNodeDockEnabled)
               for (int g = 0; g < NodeDockGroupCount(); g++)
               {
                  bool on = (gNodeDockGroups & (1 << g)) != 0;
                  ImGui::PushID(g);
                  if (FormParts::Switch(T(NodeDockGroupName(g)), &on))
                  {
                     gNodeDockGroups ^= 1 << g;
                     SaveWorkspaceSettings();
                  }
                  ImGui::PopID();
               }

            ImGui::Spacing();
            FormParts::Section(T("Minimap"));
            if (FormParts::Switch(L("Show minimap"), &gMinimapEnabled))
               SaveWorkspaceSettings();
            if (gMinimapEnabled)
            {
               const char* kCorners[] = {
                  T("Top left"), T("Top right"), T("Bottom left"), T("Bottom right")
               };
               if (FormParts::BeginCombo(L("Position"), kCorners[gMinimapCorner]))
               {
                  for (int i = 0; i < 4; i++)
                     if (MenuParts::Choice(kCorners[i], i == gMinimapCorner))
                     {
                        gMinimapCorner = i;
                        SaveWorkspaceSettings();
                     }
                  FormParts::EndCombo();
               }
               FormParts::SliderFloat(L("Size"), &gMinimapSize, params::settings::minimap_size_lo, params::settings::minimap_size_hi, UiFmt::Px, 0);
               if (ImGui::IsItemDeactivatedAfterEdit())
                  SaveWorkspaceSettings();
               FormParts::SliderFloat(L("Opacity"), &gMinimapOpacity, params::settings::minimap_opacity_lo, params::settings::minimap_opacity_hi, UiFmt::Spec::F2);
               if (ImGui::IsItemDeactivatedAfterEdit())
                  SaveWorkspaceSettings();
            }

            ImGui::Spacing();
            FormParts::Section(T("Cable Visibility"));
            bool showMod = (gCableVisibilityMask & 0x4) != 0;
            bool showAudNote = (gCableVisibilityMask & 0x2) != 0;
            bool showImg = (gCableVisibilityMask & 0x1) != 0;

            if (FormParts::Switch(L("Modulation cables"), &showMod))
            {
               gCableVisibilityMask = (gCableVisibilityMask & ~0x4) | (showMod ? 0x4 : 0);
               SaveWorkspaceSettings();
            }
            if (FormParts::Switch(L("Audio & note cables"), &showAudNote))
            {
               gCableVisibilityMask = (gCableVisibilityMask & ~0x2) | (showAudNote ? 0x2 : 0);
               SaveWorkspaceSettings();
            }
            if (FormParts::Switch(L("Image & geometry cables"), &showImg))
            {
               gCableVisibilityMask = (gCableVisibilityMask & ~0x1) | (showImg ? 0x1 : 0);
               SaveWorkspaceSettings();
            }

            ImGui::TextDisabled("%s", T("Note: Image & geometry toggle also covers palette cables."));
            ImGui::Spacing();
            if (FormParts::Button(L("Show all cables")))
            {
               gCableVisibilityMask = 0x7;
               SaveWorkspaceSettings();
            }
            FormParts::Inline();
            if (FormParts::Button(L("Hide all cables")))
            {
               gCableVisibilityMask = 0x0;
               SaveWorkspaceSettings();
            }

            SectionCard::End();
         }

         // 3. Audio Tab
         if (sTab == 2)
         {
            ImGui::Spacing();
            // Inside a DAW the host owns the audio device, rate and buffer.
            if (!Platform::PluginModeActive())
            {
            FormParts::Section(T("Audio Devices & Format"));
            const std::vector<Platform::AudioDeviceInfo> devices = Platform::AudioListDevices();
            const bool audioRunning = AudioEngine::Instance().SampleRate() > 0.0;

            std::string outputLabel = (gAudioOutputDeviceId == 0) ? T("System default") : T("Unknown device");
            for (const Platform::AudioDeviceInfo& d : devices)
               if (d.isOutput && d.deviceId == gAudioOutputDeviceId)
                  outputLabel = d.name;
            if (FormParts::BeginCombo(L("Output device"), outputLabel.c_str()))
            {
               if (MenuParts::Choice(L("System default"), gAudioOutputDeviceId == 0))
                  gAudioOutputDeviceId = 0;
               for (const Platform::AudioDeviceInfo& d : devices)
               {
                  if (!d.isOutput)
                     continue;
                  if (MenuParts::Choice(d.name.c_str(), d.deviceId == gAudioOutputDeviceId))
                     gAudioOutputDeviceId = d.deviceId;
               }
               FormParts::EndCombo();
            }

            std::string inputLabel = (gAudioInputDeviceId == 0) ? T("System default") : T("Unknown device");
            for (const Platform::AudioDeviceInfo& d : devices)
               if (d.isInput && d.deviceId == gAudioInputDeviceId)
                  inputLabel = d.name;
#if defined(_WIN32)
            // An ASIO driver is one device for input and output.
            const bool asioMode = Platform::AudioAsioAvailable() && gAudioOutputMode == 3;
            if (asioMode)
               Ui::BeginDisabled();
#else
            const bool asioMode = false;
            (void)asioMode;
#endif
            if (FormParts::BeginCombo(L("Input device"), inputLabel.c_str()))
            {
               if (MenuParts::Choice(L("System default"), gAudioInputDeviceId == 0))
               {
                  gAudioInputDeviceId = 0;
                  Platform::AudioInputCaptureSetDevice(0);
               }
               for (const Platform::AudioDeviceInfo& d : devices)
               {
                  if (!d.isInput)
                     continue;
                  if (MenuParts::Choice(d.name.c_str(), d.deviceId == gAudioInputDeviceId))
                  {
                     gAudioInputDeviceId = d.deviceId;
                     Platform::AudioInputCaptureSetDevice(d.deviceId);
                  }
               }
               FormParts::EndCombo();
            }
#if defined(_WIN32)
            if (asioMode)
            {
               Ui::EndDisabled();
               if (ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()))
                  HelpTip("%s", T("An ASIO driver is one device for input and output. Pick it under ASIO driver."));
            }
#endif

            static const double kSampleRates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
            std::string rateLabel = (gAudioSampleRate == 0.0) ? T("Device default") : "";
            if (gAudioSampleRate != 0.0)
            {
               char buf[32];
               snprintf(buf, sizeof(buf), "%s", UiFmt::Hz(gAudioSampleRate).c);
               rateLabel = buf;
            }
#if defined(_WIN32)
            Ui::BeginDisabled(!asioMode);
#endif
            if (FormParts::BeginCombo(L("Sample rate"), rateLabel.c_str()))
            {
               if (MenuParts::Choice(L("Device default"), gAudioSampleRate == 0.0))
                  gAudioSampleRate = 0.0;
               for (double rate : kSampleRates)
               {
                  char label[32];
                  snprintf(label, sizeof(label), "%s", UiFmt::Hz(rate).c);
                  if (MenuParts::Choice(label, gAudioSampleRate == rate))
                     gAudioSampleRate = rate;
               }
               FormParts::EndCombo();
            }
#if defined(_WIN32)
            Ui::EndDisabled();
            if (!asioMode && ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()))
               HelpTip("%s", T("Windows shared-mode audio always runs at the format set in Sound settings. Change the sample rate there."));
#endif

#if defined(_WIN32)
            static const int kBufferSizes[] = { 32, 64, 128, 256, 512, 1024, 2048 }; // 32 is for ASIO
#else
            static const int kBufferSizes[] = { 64, 128, 256, 512, 1024, 2048 };
#endif
            char bufferLabel[16];
            snprintf(bufferLabel, sizeof(bufferLabel), "%d", gAudioBufferFrames);
#if defined(_WIN32)
            Ui::BeginDisabled(!asioMode);
#endif
            if (FormParts::BeginCombo(L("Buffer size"), bufferLabel))
            {
               for (int frames : kBufferSizes)
               {
                  char label[16];
                  snprintf(label, sizeof(label), "%d", frames);
                  if (MenuParts::Choice(label, gAudioBufferFrames == frames))
                     gAudioBufferFrames = frames;
               }
               FormParts::EndCombo();
            }
#if defined(_WIN32)
            Ui::EndDisabled();
            if (!asioMode && ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()))
               HelpTip("%s", T("Windows shared-mode audio always runs at the device's own period. Change it in Sound settings."));
#endif

#if defined(_WIN32)
            {
               // Opt-in low-latency output. Every mode falls back toward
               // Standard if the device or driver refuses it, so choosing
               // one can never leave the app silent; takes effect on Apply.
               const char* kOutputModeLabels[] = { T("Standard (shared)"), T("Low latency (shared)"),
                                                   T("Exclusive"), T("ASIO") };
               // ASIO is only offered in a build that has it.
               const int modeCount = Platform::AudioAsioAvailable() ? 4 : 3;
               gAudioOutputMode = std::clamp(gAudioOutputMode, 0, modeCount - 1);
               if (FormParts::BeginCombo(L("Output mode"), kOutputModeLabels[gAudioOutputMode]))
               {
                  for (int i = 0; i < modeCount; i++)
                     if (MenuParts::Choice(kOutputModeLabels[i], gAudioOutputMode == i))
                     {
                        gAudioOutputMode = i;
                        SaveAudioSettings();
                     }
                  FormParts::EndCombo();
               }
               if (ImGui::IsItemHovered())
                  HelpTip("%s", T("Standard: Windows shared mode (default).\nLow latency: shared mode at the driver's smallest period (Windows 10+).\nExclusive: takes the device from other apps for the lowest latency.\nASIO: your audio interface's own driver, for the lowest latency (needs its ASIO driver installed).\nIf a mode is unavailable Infinite steps back toward Standard. Click Apply audio settings to use it."));
               if (modeCount == 4 && gAudioOutputMode == 3)
               {
                  const std::vector<std::string> drivers = Platform::AudioAsioDrivers();
                  std::string driverLabel = gAudioAsioDriver.empty() ? (drivers.empty() ? T("None installed") : drivers[0])
                                                                       : gAudioAsioDriver;
                  if (FormParts::BeginCombo(L("ASIO driver"), driverLabel.c_str()))
                  {
                     for (const std::string& name : drivers)
                        if (MenuParts::Choice(name.c_str(), name == driverLabel))
                        {
                           gAudioAsioDriver = name;
                           SaveAudioSettings();
                        }
                     FormParts::EndCombo();
                  }
               }
               const std::string driverNote = Platform::AudioDriverNote();
               if (!driverNote.empty())
                  ImGui::TextColored(app::AccentEmphasisSelected(), "%s", driverNote.c_str());
            }
#endif

            {
               // Multicore graph: independent tracks run side by side on
               // every core; One thread runs the whole graph on the audio
               // thread. Same sound either way. Applies at once.
               const char* kThreadLabels[] = { T("Auto (all cores)"), T("One thread") };
               gAudioThreads = std::clamp(gAudioThreads, 0, 1);
               if (FormParts::BeginCombo(L("Audio threads"), kThreadLabels[gAudioThreads]))
               {
                  for (int i = 0; i < 2; i++)
                     if (MenuParts::Choice(kThreadLabels[i], gAudioThreads == i))
                     {
                        gAudioThreads = i;
                        AudioEngine::Instance().SetAudioThreads(gAudioThreads);
                        SaveAudioSettings();
                     }
                  FormParts::EndCombo();
               }
               if (ImGui::IsItemHovered())
                  HelpTip(T("Auto: tracks that do not feed each other render in parallel, %d threads on this machine.\nOne thread: everything on the audio thread, as before.\nThe sound is identical either way."),
                          AudioEngine::Instance().AudioThreadsInUse());
            }

            {
               // Writes "Made with Infinite" into the file info of renders, recordings
               // and exported pictures (and a comment line into saved patches). Nothing
               // is drawn on the picture or mixed into the sound.
               bool credit = Provenance::Enabled();
               if (FormParts::Switch(L("Credit Infinite in exported files"), &credit))
               {
                  Provenance::SetEnabled(credit);
                  SaveAudioSettings();
               }
               if (ImGui::IsItemHovered())
                  HelpTip("%s", T("Adds a small note to the file info of videos, audio and images you export: Made with Infinite, by Naman Soni, and the website. It is metadata only: nothing is drawn on your picture or mixed into your sound, and your work stays yours. Turn it off any time."));
            }

            static const float kOversampleValues[] = { 1.0f, 2.0f, 4.0f };
            static const char* kOversampleLabels[] = { "1x", "2x", "4x" };
            int oversampleIdx = 0;
            for (int i = 0; i < 3; i++)
               if (kOversampleValues[i] == gAudioOversample)
                  oversampleIdx = i;
            if (FormParts::BeginCombo(L("Oversampling"), kOversampleLabels[oversampleIdx]))
            {
               for (int i = 0; i < 3; i++)
                  if (MenuParts::Choice(kOversampleLabels[i], oversampleIdx == i))
                  {
                     gAudioOversample = kOversampleValues[i];
                     SaveAudioSettings();
                  }
               FormParts::EndCombo();
            }

            if (audioRunning)
            {
               const uint32_t actualBufferFrames = Platform::AudioDeviceBufferFrames(gAudioOutputDeviceId);
               ImGui::TextDisabled(T("Active: %s, %u frames"), UiFmt::Tr(UiFmt::Hz(AudioEngine::Instance().SampleRate())).c,
                                   actualBufferFrames);
#if defined(_WIN32)
               {
                  const char* kActiveModeLabels[] = { T("standard"), T("low-latency shared"), T("exclusive"),
                                                      T("ASIO") };
                  ImGui::TextDisabled(T("Output mode in use: %s"),
                                      kActiveModeLabels[std::clamp(Platform::AudioOutputModeActive(), 0, 3)]);
                  const std::string activeDriver = Platform::AudioAsioActiveName();
                  if (!activeDriver.empty())
                     ImGui::TextDisabled(T("ASIO driver in use: %s"), activeDriver.c_str());
               }
#endif
               // Round-trip (input to output) latency estimate: what a
               // looper/overdub must compensate for. 0 = the platform cannot say.
               {
                  const double rate = AudioEngine::Instance().SampleRate();
                  const uint32_t rtFrames = Platform::AudioRoundTripLatencyFrames(gAudioOutputDeviceId);
                  if (rtFrames > 0 && rate > 0.0)
                     ImGui::TextDisabled(T("Round-trip latency: ~%s (%u frames)"),
                                         UiFmt::Tr(UiFmt::Ms((double)rtFrames * 1000.0 / rate)).c, rtFrames);
                  else
                     ImGui::TextDisabled("%s", T("Round-trip latency: unknown"));
                  if (ImGui::IsItemHovered())
                     HelpTip("%s", T("Estimate: output device + stream + buffer, plus the input device's own latency. Real hardware chains can add more (interfaces, Bluetooth, drivers)."));
               }
            }

            ImGui::Spacing();
            if (FormParts::Button(L("Apply audio settings"), ImVec2(tok::settings_window_button_w, 0)))
            {
               const bool wasRunning = AudioEngine::Instance().SampleRate() > 0.0;
               if (wasRunning)
                  AudioEngine::Instance().Stop();

               AudioEngine::Instance().SetRequestedDevice(gAudioOutputDeviceId);
               AudioEngine::Instance().SetRequestedSampleRate(gAudioSampleRate);
               AudioEngine::Instance().SetRequestedBufferFrames(gAudioBufferFrames);
               Platform::AudioSetAsioDriver(gAudioAsioDriver);
               Platform::AudioSetOutputMode(gAudioOutputMode);
               SaveAudioSettings();

               if (wasRunning)
               {
                  gAudioStartError.clear();
                  if (!StartAudioEngine(gAudioStartError))
                     fprintf(stderr, "audio device: %s\n", gAudioStartError.c_str());
               }
            }

            SectionCard::End();
            }

            FormParts::Section(T("MIDI Inputs"));
            ImGui::TextWrapped("%s", T("Every connected MIDI controller. A Midi Notes node listens to all of them or to one, and Learn picks the device and channel from the next key you play."));
            if (!Platform::MidiIsRunning())
            {
               if (FormParts::Button(L("Start MIDI")))
               {
                  std::string midiError;
                  Platform::MidiStart(midiError);
               }
            }
            else
            {
               const auto midiSources = Platform::MidiListSources();
               if (midiSources.empty())
                  ImGui::TextDisabled("%s", T("No MIDI inputs connected"));
               for (const auto& src : midiSources)
               {
                  auto off = std::find(gMidiOffSources.begin(), gMidiOffSources.end(), src.name);
                  bool on = off == gMidiOffSources.end();
                  ImGui::PushID((int)src.id);
                  if (FormParts::Check(src.name.c_str(), &on))
                  {
                     if (on)
                        gMidiOffSources.erase(off);
                     else
                        gMidiOffSources.push_back(src.name);
                     Platform::MidiSetSourceEnabled(src.id, on);
                     SaveAudioSettings();
                  }
                  ImGui::PopID();
               }
            }
            SectionCard::End();
         }

         // 4. General & Performance Tab
         if (sTab == 3)
         {
            if (!Platform::PluginModeActive()) // the DAW project saves the patch
            {
            ImGui::Spacing();
            FormParts::Section(T("Autosave"));
            if (gAutosaveFailed)
            {
               Ui::PushTextTone(tok::RoleV4(tok::col::text_err));
               ImGui::TextUnformatted(T("Autosave is FAILING - save manually"));
               ImGui::PopStyleColor();
               if (ImGui::IsItemHovered())
               {
                  const std::string path = AutosavePath();
                  Tip::Show(T("Could not write %s.\nCheck permissions and free disk space."),
                                    path.empty() ? T("the settings directory") : path.c_str());
               }
            }
            if (FormParts::Switch(L("Autosave enabled"), &gAutosaveEnabled))
               SaveGeneralSettings();
            int seconds = gAutosaveSeconds;
            if (FormParts::SliderInt(L("Autosave interval"), &seconds, params::settings::seconds_lo, params::settings::seconds_hi, T("%d s")))
               gAutosaveSeconds = seconds;
            if (ImGui::IsItemDeactivatedAfterEdit())
               SaveGeneralSettings();
            }

            ImGui::Spacing();
            FormParts::Section(T("Performance & Rendering"));
            const char* kFpsLabels[] = { T("Unlimited"), "30", "60", "120" };
            static const int kFpsValues[] = { 0, 30, 60, 120 };
            int current = 0;
            for (int i = 0; i < 4; i++)
               if (kFpsValues[i] == gTargetFps)
                  current = i;

            // Vsync's own present-time wait already paces the frame; layering
            // the sleep-based cap on top of it fights the driver's vsync
            // quantization (frame times land on multiples of the display's
            // real refresh interval, not the requested budget), producing
            // uneven pacing instead of a clean cap. So the two are mutually
            // exclusive rather than combined - matches how most games do it.
            Ui::BeginDisabled(gVsync);
            if (FormParts::BeginCombo(L("Target FPS"), kFpsLabels[current]))
            {
               for (int i = 0; i < 4; i++)
               {
                  if (MenuParts::Choice(kFpsLabels[i], current == i))
                  {
                     gTargetFps = kFpsValues[i];
                     SaveGeneralSettings();
                  }
               }
               FormParts::EndCombo();
            }
            Ui::EndDisabled();
            if (gVsync && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
               HelpTip("%s", T("Disabled while Vsync is on - Vsync alone paces the frame.\nTurn Vsync off to use a manual FPS cap."));

            if (FormParts::Switch(L("Vsync"), &gVsync))
            {
               SetCanvasSwapInterval(gVsync ? 1 : 0);
               SaveGeneralSettings();
            }

            if (FormParts::Switch(L("Light mode"), &gLightMode))
               SaveGeneralSettings();
            ImGui::TextWrapped("%s", T("For older laptops: Infinite draws the interface and visuals at 30 frames a second at most, with Vsync on or off, so drawing uses less of the processor and graphics chip."));

            {
               const char* renderer = (const char*)glGetString(GL_RENDERER);
               ImGui::TextDisabled("%s: %s", T("Graphics"), renderer ? renderer : T("unknown"));
               if (Platform::GpuPreferenceSupported())
               {
                  const char* gpuLabels[] = { T("System default"), T("Power saving (integrated GPU)"), T("High performance (discrete GPU)") };
                  const int gpu = Platform::GpuPreference();
                  if (FormParts::BeginCombo(L("Graphics processor"), gpuLabels[gpu]))
                  {
                     for (int i = 0; i < 3; i++)
                        if (MenuParts::Choice(gpuLabels[i], gpu == i))
                           Platform::SetGpuPreference(i);
                     FormParts::EndCombo();
                  }
                  ImGui::TextDisabled("%s", T("For computers with more than one GPU. Takes effect the next time Infinite starts."));
               }
            }

            ImGui::Spacing();
            ImGui::Spacing();
            FormParts::Section(T("Movement Log"));
            bool moveLogEnabled = MovementLog::IsEnabled();
            if (FormParts::Switch(L("Record movement log"), &moveLogEnabled))
            {
               MovementLog::SetEnabled(moveLogEnabled);
            }
            if (FormParts::Button(L("Open log folder")))
            {
               std::string dir = MovementLog::GetLogDirectory();
               if (!dir.empty())
                  Platform::RevealInFileManager(dir);
            }
            FormParts::Inline();
            const uint64_t folderBytes = MovementLog::GetLogFolderSizeBytes();
            const float folderMB = (float)folderBytes / (1024.0f * 1024.0f);
            ImGui::Text(T("(%s used)"), UiFmt::Tr(UiFmt::MB(folderMB)).c);

            static const char* kCapLabels[] = { "256 MB", "1 GB", "4 GB" };
            static const uint64_t kCapValues[] = { 256ULL * 1024 * 1024, 1024ULL * 1024 * 1024, 4096ULL * 1024 * 1024 };
            uint64_t curCap = MovementLog::GetRetentionCapBytes();
            int capIdx = 1;
            for (int i = 0; i < 3; i++)
            {
               if (curCap == kCapValues[i])
                  capIdx = i;
            }
            if (FormParts::BeginCombo(L("Retention cap"), kCapLabels[capIdx]))
            {
               for (int i = 0; i < 3; i++)
               {
                  if (MenuParts::Choice(kCapLabels[i], capIdx == i))
                  {
                     MovementLog::SetRetentionCapBytes(kCapValues[i]);
                  }
               }
               FormParts::EndCombo();
            }

            ImGui::Spacing();
            FormParts::Section(T("Learning"));
            {
               // Local only: what you keep and play, so the generator learns your taste (LearningLog). Off stops every
               // writer, the movement log included; Forget me deletes the folder.
               bool learn = LearningLog::Enabled();
               if (FormParts::Switch(L("Learn from my playing"), &learn))
               {
                  LearningLog::SetEnabled(learn);
                  MovementLog::SetEnabled(learn);
                  SaveWorkspaceSettings();
               }
               ImGui::TextDisabled("%s", T("Kept takes, notes you play and saved patches stay on this computer."));
               if (FormParts::Button(L("Open learning folder")))
               {
                  const std::string dir = LearningLog::Dir();
                  if (!dir.empty())
                     Platform::RevealInFileManager(dir);
               }
               FormParts::Inline();
               static double sLearnSizedAt = -10.0; // walking the folder every frame would cost; once a second
               static float sLearnMB = 0.0f;
               if (ImGui::GetTime() - sLearnSizedAt > tok::motion_s_rescan)
               {
                  sLearnMB = (float)LearningLog::FolderBytes() / (1024.0f * 1024.0f);
                  sLearnSizedAt = ImGui::GetTime();
               }
               ImGui::Text(T("(%s used)"), UiFmt::Tr(UiFmt::MB(sLearnMB)).c);
               // Two clicks: the first arms it for four seconds.
               static double sForgetArmed = -1.0;
               const bool armed = sForgetArmed >= 0.0 && ImGui::GetTime() - sForgetArmed < tok::motion_s_confirm;
               if (FormParts::Button(armed ? L("Click again to delete everything learned") : L("Forget me")))
               {
                  if (armed)
                  {
                     LearningLog::ForgetMe();
                     sForgetArmed = -1.0;
                  }
                  else
                     sForgetArmed = ImGui::GetTime();
               }
            }

            ImGui::Spacing();
            FormParts::Section(T("Diagnostics"));
            {
               bool ct = CategoryColors::GetCookTimes();
               if (FormParts::Switch(L("Cook times"), &ct))
                  CategoryColors::SetCookTimes(ct);
               ImGui::TextDisabled("%s", T("Shows how long each node takes to cook, on the node."));
            }
            if (FormParts::Button(L("Copy system info")))
               CopySystemInfo();
            if (FormParts::Button(L("Reveal logs")))
               Platform::RevealLogs();

            // Inside a DAW: no app updates or plugin install (the app does both).
            if (!Platform::PluginModeActive())
            {
            ImGui::Spacing();
            FormParts::Section(T("Application & Updates"));
            ImGui::Text(T("Version: %s"), INFINITE_VERSION_STRING);
            {
               bool autoCheck = UpdateCheck::AutoCheckEnabled();
               if (FormParts::Switch(L("Check on launch"), &autoCheck))
                  UpdateCheck::SetAutoCheckEnabled(autoCheck);
               ImGui::TextDisabled("%s", T("Asks GitHub Releases once when Infinite starts. Nothing else is sent."));
            }
            {
               static bool sCardOn = !AppPaths::LauncherCardOff();
               if (FormParts::Switch(L("Launcher card at start"), &sCardOn))
                  AppPaths::SetLauncherCardOff(!sCardOn);
            }
            if (FormParts::Button(L("Check for updates...")))
            {
               UpdateCheck::Start();
               gShowUpdateCheckModal = true;
            }

            }

            SectionCard::End();
         }

         // 5. Field Language Reference Tab
         if (sTab == 4)
         {
            static char sFilterBuf[64] = "";
            static int sSelectedSection = 0;
            const char* const kSections[] = {
               "All Topics",
               "1. Core Principles",
               "2. Domains & Reserved Names",
               "3. Declarations (param, state, attrib)",
               "4. Types & Vectors",
               "5. Operators & Math Functions",
               "6. Domain Transfer Operators",
               "7. Branching, Loops & Control Flow",
               "8. Field Synth, Effect & Notes",
               "9. Field Graph",
               "10. Canonical Recipes"
            };

            ImGui::Spacing();
            ImGui::SetNextItemWidth(tok::settings_field_w_lg);
            FormParts::BareCombo("##fieldtopic", &sSelectedSection, kSections, IM_ARRAYSIZE(kSections), 220.0f);
            FormParts::Inline(0.0f, tok::settings_inline_catalog);
            FormParts::SearchInput("##fieldsearch", "Search functions / syntax...", sFilterBuf, sizeof(sFilterBuf), 220.0f);
            if (sFilterBuf[0] != '\0')
            {
               FormParts::Inline(0.0f, tok::settings_window_inline_layout);
               const float btnW = ImGui::GetFrameHeight();
               if (ActionButton::Draw("##clearfieldsearch", ImVec2(btnW, 0)))
                  sFilterBuf[0] = '\0';
               ImDrawList* dl = ImGui::GetWindowDrawList();
               const ImVec2 bmin = ImGui::GetItemRectMin();
               const ImVec2 bmax = ImGui::GetItemRectMax();
               const ImVec2 center((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
               const float iconSize = (bmax.y - bmin.y) * tok::settings_icon_size_ratio;
               const ImU32 col = ImGui::IsItemHovered() ? ImGui::GetColorU32(ImGuiCol_Text) : ImGui::GetColorU32(ImGuiCol_TextDisabled);
               glyph::DrawX(dl, center, iconSize, col);
            }

            static std::string sFieldSkillStatus;
            if (FormParts::Button(L("Install AI Skill##fieldLanguage")))
            {
               const std::string folder = Platform::OpenFolderDialog("Choose folder for the Field Language AI skill file");
               if (!folder.empty())
                  sFieldSkillStatus = SaveAISkillFile(folder, "infinite-field-language.md", AISkillContent::kFieldLanguageMarkdown);
            }
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Save a Field-language reference file you can hand to any AI assistant\n(or drop into ~/.claude/skills/) so it can write Field kernels for you."));
            if (!sFieldSkillStatus.empty())
            {
               FormParts::Inline();
               ImGui::TextDisabled("%s", sFieldSkillStatus.c_str());
            }

            ImGui::Spacing();
            // i18n-skip-begin: Field language reference stays English (code vocabulary)
            // See DrawModMatrixDocked's inner-content child for why
            // AlwaysUseWindowPadding is needed alongside Border now.
            LibraryParts::BeginWell("##fieldrefcontent");
            FormParts::PushReferenceStyle();
            ImGui::PushTextWrapPos(0.0f);   // bullets, table cells and coloured lines wrap at the edge instead of widening the page

            auto MatchesFilter = [](const char* text) -> bool {
               if (sFilterBuf[0] == '\0') return true;
               std::string str(text);
               std::string q(sFilterBuf);
               auto toLower = [](std::string& s) {
                  for (char& c : s) c = (char)std::tolower((unsigned char)c);
               };
               toLower(str);
               toLower(q);
               return str.find(q) != std::string::npos;
            };

            auto DrawCodeBox = [](const char* code, const char* copyId) { CodeBlock::Draw(code, copyId); };

            // Section 1: Core Principles
            if ((sSelectedSection == 0 || sSelectedSection == 1) && MatchesFilter("principles primitive kernel inferred rates bare names"))
            {
               FormParts::Heading(T("1. Core Principles"));
               FormParts::Bullet("One Primitive: A kernel is a body of code run once per element of its domain.");
               FormParts::Bullet("Inferred Rates: There is no @rate keyword. The compiler infers domain rates automatically from dependencies.");
               FormParts::Bullet("Bare Names: Never use '@' sigils. Plain names are used everywhere (e.g. P.y += bass * 2, never @P.y).");
               FormParts::Bullet("Real-Time Safe: Bounded loops, no dynamic heap allocation or recursion on execution threads.");
               FormParts::Bullet("Nodes: Field Pixel (pixel), Field Modifier and Field Primitive (element), Field Synth, Field Effect and Field Notes (sample), Field Graph (graph).");
               FormParts::Bullet("Live: press Apply in the node's editor (Revert goes back to the last applied text); compile errors name the line.");
               ImGui::Spacing();
            }

            // Section 2: Domains & Reserved Names
            if ((sSelectedSection == 0 || sSelectedSection == 2) && MatchesFilter("domains reserved frame element pixel sample graph age note"))
            {
               FormParts::Heading(T("2. Domains & Reserved Names"));
               if (ListRow::BeginTable("##domainstbl", tok::settings_table_columns_lg, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg))
               {
                  ImGui::TableSetupColumn("Domain", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_col_w);
                  ImGui::TableSetupColumn("Rate / Backend", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_xs);
                  ImGui::TableSetupColumn("Reserved Names", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_sm);
                  ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_xl);
                  ImGui::TableHeadersRow();

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("frame"));
                  ImGui::TableNextColumn(); ImGui::TextDisabled("%s", T("60 fps / Bytecode VM"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("t, dt, frame, age, pi"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Time in seconds, delta time, global frame counter, cooks since this node's state was cleared (seed a simulation when age == 0), pi."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("element"));
                  ImGui::TableNextColumn(); ImGui::TextDisabled("%s", T("60 x N / Bytecode VM"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("P, N, uv, Cd, i, count"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Position (vec3), Normal (vec3), UV (vec2), Color (vec3), vertex index, total count."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("pixel"));
                  ImGui::TableNextColumn(); ImGui::TextDisabled("%s", T("60 x W x H / GLSL"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("uv, xy, col, res, aspect, alpha, age"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Normalized UV [0..1], Pixel XY, Output color (vec3), Screen resolution, aspect ratio, output alpha."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("sample"));
                  ImGui::TableNextColumn(); ImGui::TextDisabled("%s", T("48 kHz / Register VM"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("in, out, sr, n, freq, gate, noteOn, notePitch, noteVel"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Audio in/out, sample rate (sr), sample index (n), voice note Hz (freq), gate (1.0/0.0), the latest note event. Field Notes adds noteNum and beat."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("graph"));
                  ImGui::TableNextColumn(); ImGui::TextDisabled("%s", T("Edit time / Interpreter"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("(none)"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Node graph metaprogramming: emit(), connect(), set(), place()."));

                  ImGui::EndTable();
               }
               ImGui::Spacing();
            }

            // Section 3: Declarations
            if ((sSelectedSection == 0 || sSelectedSection == 3) && MatchesFilter("declarations param state attrib output input image img offset sampling table geometry audio pin"))
            {
               FormParts::Heading(T("3. Declarations"));
               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("param <type> <name> = <default> [<min>, <max>]"));
               ImGui::TextWrapped("%s", T("Declares an exposed control that auto-creates an interactive, modulatable knob/slider in the node UI."));
               DrawCodeBox("param float cutoff = 0.5 [0, 1]\nparam float resonance = 1.2 [0.1, 4.0]", "cb_param");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("state <type> <name> = <init>"));
               ImGui::TextWrapped("%s", T("Persistent delay cell (one execution unit of memory). Essential for feedback loops, filters, and integrators."));
               DrawCodeBox("state float z = 0\nz += (in - z) * cutoff\nout = z", "cb_state");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("input pixel image img; img(coord)"));
               ImGui::TextWrapped("%s", T("Field Pixel: img is the current-pixel RGBA input. img(vec2) samples it at normalized coordinates, clamped to the source's edge texel centres. Filtering follows the source sampler (normally linear). Only a declared image input is callable; col is the RGB output. No connected image reads transparent black."));
               DrawCodeBox("input pixel image img;\nc = img(uv + vec2(1.0 / res.x, 0));\ncol = c.rgb; alpha = c.a;", "cb_imageoffset");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("attrib <type> <name> = <init>"));
               ImGui::TextWrapped("%s", T("Declares custom per-element attributes living on geometry points or vertices."));
               DrawCodeBox("attrib float heat = 0\nheat += bass * 0.1\nCd = vec3(heat, 0.2, 1.0 - heat)", "cb_attrib");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("state <type> <name>[<size>] = <init>"));
               ImGui::TextWrapped("%s", T("A state table: a fixed-size array of cells, indexed with name[idx]. The size is a compile-time integer literal; a table cannot be read as a bare name."));
               DrawCodeBox("state float hist[16] = 0\nhist[frame % 16] = level", "cb_table");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("output <domain> <type> <name> = <expr>   /   input <domain> <type> <name>"));
               ImGui::TextWrapped("%s", T("Adds a pin to the node. Types are the scalar and vector types plus three pin types: geometry (input only, a whole mesh), audio (a sample-domain float) and image (a pixel-domain vec4). An output frame float becomes a modulation source."));
               DrawCodeBox("output frame float level = 0.5 + 0.5 * sin(t)\ninput pixel image img", "cb_pins");
            }

            // Section 4: Types & Vectors
            if ((sSelectedSection == 0 || sSelectedSection == 4) && MatchesFilter("types vectors vec2 vec3 vec4 swizzle rank polymorphism"))
            {
               FormParts::Heading(T("4. Types & Rank Polymorphism"));
               FormParts::Bullet("Types: float, int, bool, vec2, vec3, vec4.");
               FormParts::Bullet("Swizzling: Components .x .y .z .w and .r .g .b .a. Multi-component swizzles like P.xz or col.bgr are supported.");
               FormParts::Bullet("Rank Polymorphism: Scalars implicitly broadcast across all vector lanes when combined.");
               DrawCodeBox("P *= 2.0;               # Scalar 2.0 broadcasts across vec3 P\nCd = vec3(1, 0, 0);     # RGB Red assignment\nvec2 st = uv.yx;        # Swizzle coordinate inversion", "cb_types");
            }

            // Section 5: Operators & Math Functions
            if ((sSelectedSection == 0 || sSelectedSection == 5) && MatchesFilter("operators math functions sin cos lerp mix step rand noise sh bend pinch mirror skew formant"))
            {
               FormParts::Heading(T("5. Operators & Built-in Math Functions"));
               if (ListRow::BeginTable("##opstbl", tok::settings_table_columns_sm, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg))
               {
                  ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_xs);
                  ImGui::TableSetupColumn("Functions / Operators", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_md);
                  ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_xl);
                  ImGui::TableHeadersRow();

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Operators"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", "+ - * / % ^, += -= *= /=");
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("^ is right-associative power (2^3 == 8)."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Logic & Compare"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "== != < <= > >=, && || !");
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Standard boolean comparisons and logic gates."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Trigonometry"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("sin, cos, tan, atan2"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Standard trig functions (radians)."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Math Utilities"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("abs, sign, floor, ceil, round, fract, mod, fmod, clamp, lerp, mix"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("lerp(a, b, t) and mix(a, b, t) are linear interpolation; mod and fmod are the floating-point remainder."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Advanced Math"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("step, smoothstep, pow, sqrt, exp, log, min, max, if(c, a, b)"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Threshold and Hermite interpolation, exponents, roots, min/max bounds, a select that evaluates both sides."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Vector Math"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("length, distance, normalize, dot, cross"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Vector norms, distance between points, dot/cross products."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Pure Randomness"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("rand, noise, sh"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("f() f(speed) f(min, max) f(min, max, speed, seed). rand jumps, noise glides, sh samples and holds. Deterministic in time and seed."));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("Phase Shapes"));
                  ImGui::TableNextColumn(); ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("bend, pinch, mirror, skew, formant"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("shape(phase, amount): warps a 0..1 phase the way Wavetable's warps do. Amount 0 (ratio 1 for formant) leaves it unchanged."));

                  ImGui::EndTable();
               }
               ImGui::Spacing();
            }

            // Section 6: Domain Transfer Operators
            if ((sSelectedSection == 0 || sSelectedSection == 6) && MatchesFilter("transfers reduce rms mean resample downsample map broadcast"))
            {
               FormParts::Heading(T("6. Domain Transfer Operators"));
               ImGui::TextWrapped("%s", T("element, pixel and sample are mutually incomparable domains - they never join implicitly. Every crossing between them goes through frame, either explicitly (reduce/resample/downsample) or via a reduce."));
               ImGui::Spacing();

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("reduce.<op>(x) - many to one, written explicitly"));
               FormParts::Bullet("Ops: reduce.sum, reduce.rms, reduce.mean, reduce.min, reduce.max.");
               FormParts::Bullet("reduce.rms(in, loHz, hiHz) : 3-arg band-limited RMS, Sample domain only (Sample -> Frame).");
               FormParts::Bullet("Sample -> Frame only compiles inside a Field Synth/Effect (sample) kernel - 'in' is a sample-domain name, unreadable from element/pixel.");
               FormParts::Bullet("In the sample domain, reduce.rms(in, loHz, hiHz) is output-only: write it as 'output frame float name = reduce.rms(in, lo, hi)' (max one per kernel). The result cannot be read back into that same kernel's per-sample lines - it is a pin, driven onto another node's param through the modulation matrix.");
               DrawCodeBox("# inside a sample-domain kernel (Field Synth / Field Effect)\noutput frame float bass = reduce.rms(in, 20, 200)   # exposed as a pin, not usable below\nout = in   # per-sample processing is independent of the line above", "cb_reduce");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("map(N) { ... } - one kernel invocation per lane, explicit"));
               ImGui::TextWrapped("%s", T("Runs the body N times, once per lane, inside element or pixel kernels (the body domain must be the same or finer than the surrounding one). Cost is N x the body. The lane index inside the body is map_index; N must be a compile-time constant (1-64)."));

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("broadcast - one to many, implicit, NEVER written"));
               ImGui::TextWrapped("%s", T("Coarse \xE2\x86\x92 fine happens automatically via rate inference. Writing broadcast(...) is a compile error."));
               DrawCodeBox("amount = 0.5 + 0.5 * sin(t)   # frame domain\nP.y += amount                  # element domain reads it, no syntax needed", "cb_broadcast");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("resample(x, Domain) - read domain A while standing in domain B"));
               ImGui::TextWrapped("%s", T("Domain is a bare identifier: frame, element, pixel or sample. Samples rather than aggregates, so fine \xE2\x86\x92 coarse can alias - prefer reduce.rms for levels/envelopes."));
               DrawCodeBox("level = resample(lfo, sample)   # frame -> sample, held for the block", "cb_resample");

               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("downsample(x, k) - run at a fraction of the ambient rate"));
               ImGui::TextWrapped("%s", T("k must be a compile-time constant integer literal >= 1. A non-constant k is refused at compile time."));
               DrawCodeBox("slow = downsample(lfo, 32)   # evaluates lfo once every 32 samples", "cb_downsample");
            }

            // Section 7: Branching & Control Flow
            if ((sSelectedSection == 0 || sSelectedSection == 7) && MatchesFilter("branching if else for loop control flow predication cost"))
            {
               FormParts::Heading(T("7. Branching, Loops & Control Flow"));
               ImGui::TextWrapped("%s", T("Field allows data-dependent branching (unlike Kronos, which forbids it entirely). Every branch has a real cost that depends on the domain it runs in - always know which domain you're in before you branch."));
               DrawCodeBox("if (P.y > 0.5) { Cd = vec3(1, 0, 0) }", "cb_if_stmt");

               if (ListRow::BeginTable("##branchtbl", tok::settings_table_columns_sm, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg))
               {
                  ImGui::TableSetupColumn("Domain", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_xxs);
                  ImGui::TableSetupColumn("Lowering", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_xs);
                  ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthStretch, tok::settings_window_column_col_w_lg);
                  ImGui::TableHeadersRow();

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("frame"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("real branch"));
                  ImGui::TableNextColumn(); FormParts::Heading(T("free"));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("element"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("real branch"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("breaks vectorization of the batch"));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("sample"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("real branch"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("mispredict risk on the audio thread"));

                  ImGui::TableNextColumn(); ImGui::Text("%s", T("pixel"));
                  ImGui::TableNextColumn(); ImGui::Text("%s", T("predication"));
                  ImGui::TableNextColumn(); ImGui::TextColored(tok::RoleV4(tok::col::role_modulation), "%s", T("always pays the sum of both sides (GPU evaluates both)"));

                  ImGui::EndTable();
               }
               ImGui::Spacing();
               ImGui::TextWrapped("%s", T("The function form if(cond, a, b) also exists (from the '=' parameter-expression language) and always evaluates both branches with no short-circuit - it is not the same construct as the statement form above, but both are valid Field/expression syntax."));
               ImGui::Spacing();
               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("for (init; cond; step) { ... }"));
               ImGui::TextWrapped("%s", T("Loops are bounded. In the sample domain the bounds must be compile-time integer constants and the loop is unrolled (with a cap); a Field Graph loop stops at an iteration limit."));
               DrawCodeBox("for (k = 0; k < 4; k += 1) { P.y += sin(P.x * (k + 1) + t) * 0.1 / (k + 1) }", "cb_for");
            }

            // Section 8: Field Synth, Effect & Notes
            if ((sSelectedSection == 0 || sSelectedSection == 8) && MatchesFilter("sample synth effect notes delay tick deg note noteNum beat arp"))
            {
               FormParts::Heading(T("8. Field Synth, Effect & Notes (sample domain)"));
               ImGui::TextWrapped("%s", T("Sample kernels run on the audio thread. They have a smaller function set: abs, floor, ceil, clamp, lerp, min, max, pow, sqrt, exp, log, sin, cos, tan, if, plus the calls below."));
               ImGui::Spacing();
               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("delay(x, samples)"));
               ImGui::TextWrapped("%s", T("A delay line; the length is a positive integer literal. Total delay memory per kernel is capped."));
               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("tick(division)"));
               ImGui::TextWrapped("%s", T("1.0 on the sample where the transport crosses a beat division (1/16, 1/8, 1/4...), else 0."));
               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("deg(degree)"));
               ImGui::TextWrapped("%s", T("MIDI note of a scale degree in the project key and scale (top bar)."));
               ImGui::TextColored(app::AccentEmphasisSelected(), "%s", T("note(pitch, vel, len)   - Field Notes only"));
               ImGui::TextWrapped("%s", T("A statement that sends a note out of the node's notes pin; len is in beats (0 = as long as the incoming note). rand() with no arguments is also Field Notes only. noteNum is the incoming note number, beat the transport position in beats."));
               DrawCodeBox("# Field Notes: Euclidean rhythm on the scale root\nparam float hits = 5 [1, 16]\nstate float step = 0\nif (tick(1/16) > 0.5) {\n   on = floor((step + 1) * hits / 16 + 0.001) - floor(step * hits / 16 + 0.001)\n   note(deg(0), 0.9 * on, 1/16)\n   step = (step + 1) % 16\n}", "cb_notes");
               DrawCodeBox("# Field Effect: feedback echo\nparam float fb = 0.4 [0, 0.9]\nstate float y = 0\ny = in + delay(y, 12000) * fb\nout = y", "cb_delay");
            }

            // Section 9: Field Graph
            if ((sSelectedSection == 0 || sSelectedSection == 9) && MatchesFilter("graph metaprogramming emit connect set place"))
            {
               FormParts::Heading(T("9. Field Graph (graph domain)"));
               ImGui::TextWrapped("%s", T("Runs at edit time and builds nodes on the canvas. emit(\"Node Name\", key) adds a node and returns a handle (the key keeps it stable across re-runs), connect(a, outPin, b, inPin) patches a cable, set(handle, \"param\", value) sets a param, place(handle, x, y) positions it. Nodes it made are updated, not duplicated, when you apply again."));
               DrawCodeBox("seq = emit(\"Note Sequencer\", 0)\nsynth = emit(\"Wavetable\", 1)\nout = emit(\"Audio Out\", 2)\nconnect(seq, 0, synth, 0)\nconnect(synth, 0, out, 0)\nplace(seq, -200, 0)\nplace(out, 200, 0)", "cb_graph");
            }

            // Section 10: Canonical Recipes
            if ((sSelectedSection == 0 || sSelectedSection == 10) && MatchesFilter("recipes synth filter ripple sdf resonator glow example templates"))
            {
               FormParts::Heading(T("10. Canonical Recipes"));
               ImGui::TextWrapped("%s", T("Ready-to-use starting points - copy into a Field node's editor and adjust the param ranges."));
               ImGui::Spacing();

               FormParts::Heading(T("Audio Synth: Sine Oscillator (Field Synth Node)"));
               DrawCodeBox("state float phase = 0\nphase = phase + freq / sr\nphase = phase - floor(phase)\nout = sin(phase * 6.283185) * gate", "cb_recipe_synth");

               FormParts::Heading(T("Audio Effect: 1-Pole Lowpass Filter (Field Effect Node)"));
               DrawCodeBox("param float cutoff = 0.25 [0.01, 0.99]\nstate float z = 0\nz += (in - z) * cutoff\nout = z", "cb_recipe_filter");

               FormParts::Heading(T("Audio Effect: Expose a Bass Level (Field Effect Node, reduce.rms)"));
               ImGui::TextWrapped("%s", T("reduce.rms(in, lo, hi) is output-only in v1: it must be its own 'output frame float <name> = reduce.rms(in, lo, hi)' declaration (at most one per kernel), and that value cannot be read back into this same kernel's per-sample lines - it can only be exposed as a pin and driven onto another node's param through the modulation matrix. Signal processing on 'in' happens independently, in ordinary per-sample lines."));
               DrawCodeBox("param float boost = 1.5 [0.5, 4.0]\noutput frame float bass = reduce.rms(in, 20.0, 200.0)\nout = in * boost", "cb_recipe_wah");

               FormParts::Heading(T("Geometry Deformer: Wave Ripple (Field Modifier Node)"));
               DrawCodeBox("param float speed = 2.0 [0, 10]\nparam float height = 0.3 [0, 2]\ndist = length(P.xz)\nP.y += sin(dist * 4.0 - t * speed) * height\nCd = vec3(0.5 + 0.5 * sin(P.y * 5.0), 0.4, 0.8)", "cb_recipe_geom");

               FormParts::Heading(T("Pixel Shader: Radial Glow SDF (Field Pixel Node)"));
               DrawCodeBox("param float radius = 0.3 [0.05, 0.8]\np = uv - vec2(0.5, 0.5)\nd = length(p) - radius\nglow = clamp(0.02 / (abs(d) + 0.02), 0.0, 1.0)\ncol = vec3(glow * 0.9, glow * 0.4, glow * 1.0)", "cb_recipe_pixel");

               ImGui::TextWrapped("%s", T("Want geometry or pixels to react to audio? A single kernel can't read 'in' from an element or pixel domain - drive a param from an audio-analysis node through the modulation matrix instead, and reference the param (e.g. 'height' above) from within the geometry/pixel kernel."));
            }

            // i18n-skip-end
            ImGui::PopTextWrapPos();
            FormParts::PopReferenceStyle();
            LibraryParts::EndWell();
         }

         // 6. Expression Globals Tab
         if (sTab == 5)
         {
            ImGui::Spacing();
            FormParts::PushReferenceStyle();
            FormParts::Section(T("Expression Globals"));
            ImGui::TextDisabled("%s", T("Named values every '=' parameter expression can read."));
            ImGui::TextDisabled("%s", T("Each row sees t and the rows above it:  beat = mod(t * 2, 1) < 0.5"));
            ImGui::TextDisabled("%s", T("Saved as your app-wide default - every new patch starts with this set."));
            if (PanelKit::FoldHeader(L("Language Reference"), false, false))
            {
               // i18n-skip-begin: expression vocabulary
               ImGui::TextDisabled("%s", T("operators   + - * / % ^   < <= > >= == !=   && || !   . (swizzle)"));
               ImGui::TextDisabled("%s", T("functions   sin cos tan atan2 abs sign sqrt exp log pow"));
               ImGui::TextDisabled("%s", T("            floor ceil round fract mod fmod min max clamp lerp mix"));
               ImGui::TextDisabled("%s", T("            step(edge,x) smoothstep(e0,e1,x) if(cond,a,b)"));
               ImGui::TextDisabled("%s", T("            length normalize distance dot cross"));
               ImGui::TextDisabled("%s", T("            rand/noise/sh: f() f(speed) f(min,max) f(min,max,speed,seed)"));
               ImGui::TextDisabled("%s", T("            phase shapes: bend pinch mirror skew formant (phase, amount)"));
               ImGui::TextDisabled("%s", T("vectors     vec2(x,y) vec3(x,y,z) vec4(x,y,z,w) or splat vec3(1)"));
               ImGui::TextDisabled("%s", T("            swizzles: .xy .xyz .xyzw or .rg .rgb .rgba (e.g. P.xz, Cd.bgr)"));
               ImGui::TextDisabled("%s", T("bound       t = transport seconds, pi"));
               ImGui::TextDisabled("%s", T("in a param  lo / hi = that param's own range, plus its siblings"));
               ImGui::TextDisabled("%s", T("            a sibling of the same name shadows a global"));
               // i18n-skip-end
            }

            static std::string sExprSkillStatus;
            if (FormParts::Button(L("Install AI Skill##exprGlobals")))
            {
               const std::string folder = Platform::OpenFolderDialog("Choose folder for the Expression Globals AI skill file");
               if (!folder.empty())
                  sExprSkillStatus = SaveAISkillFile(folder, "infinite-expression-globals.md", AISkillContent::kExpressionGlobalsMarkdown);
            }
            if (ImGui::IsItemHovered())
               HelpTip("%s", T("Save a reference file you can hand to any AI assistant\n(or drop into ~/.claude/skills/) so it can write '=' expressions and Globals for you."));
            if (!sExprSkillStatus.empty())
            {
               FormParts::Inline();
               ImGui::TextDisabled("%s", sExprSkillStatus.c_str());
            }
            SectionCard::End();
            FormParts::Section(T("Globals"));

            std::vector<ExprGlobals::Global>& globals = ExprGlobals::All();
            int removeAt = -1;
            for (size_t i = 0; i < globals.size(); i++)
            {
               ExprGlobals::Global& g = globals[i];
               ImGui::PushID((int)i);

               char nameBuf[64];
               snprintf(nameBuf, sizeof(nameBuf), "%s", g.name.c_str());
               ImGui::SetNextItemWidth(tok::settings_field_w_sm);
               FieldWell::PushStyle();
               const std::string nameBefore = g.name;
               const bool nameEdited = FieldWell::InputText("##name", nameBuf, sizeof(nameBuf));
               FieldWell::PopStyle();
               if (nameEdited)
               {
                  g.name = nameBuf;
                  gPatchDirty = true;
                  SaveDefaultExprGlobals();
               }
               PanelKit::UndoOnChange(&g.name, nameBefore); // one step per typing session, not per key

               FormParts::Inline();
               ImGui::TextUnformatted("=");
               FormParts::Inline();

               char exprBuf[512];
               snprintf(exprBuf, sizeof(exprBuf), "%s", g.expr.c_str());
               Ui::FillNextLeaving(tok::settings_window_span);   // room for the live value and the remove button
               FieldWell::PushStyle();
               const std::string exprBefore = g.expr;
               const bool exprEdited = FieldWell::InputText("##expr", exprBuf, sizeof(exprBuf));
               FieldWell::PopStyle();
               if (exprEdited)
               {
                  g.expr = exprBuf;
                  gPatchDirty = true;
                  SaveDefaultExprGlobals();
               }
               PanelKit::UndoOnChange(&g.expr, exprBefore);

               // The value readout is live, so its text width changes every
               // frame ("0.5865" vs "-12.3400"), and a plain SameLine() passed
               // that jitter straight down the row - the delete button visibly
               // slid left and right while the globals evaluated. Both columns
               // are pinned to fixed x instead: the number is right-aligned
               // against a fixed edge (digits grow leftwards, the way any
               // numeric column should) and the button sits at a constant x,
               // so nothing downstream of a variable-width string can move.
               const float btnW = ImGui::GetFrameHeight();

               char valueText[32];
               snprintf(valueText, sizeof(valueText), "%s", UiFmt::F4(g.value).c);
               FormParts::Inline();
               Ui::AlignRight(ImGui::CalcTextSize(valueText).x + ImGui::GetStyle().ItemSpacing.x + btnW);
               ImGui::TextDisabled("%s", valueText);
               FormParts::Inline();
               Ui::AlignRight(btnW);
               {
                  if (ActionButton::Draw("##removeexprglobal", ImVec2(btnW, 0)))
                     removeAt = (int)i;
                  ImDrawList* dl = ImGui::GetWindowDrawList();
                  const ImVec2 bmin = ImGui::GetItemRectMin();
                  const ImVec2 bmax = ImGui::GetItemRectMax();
                  const ImVec2 center((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
                  const float iconSize = (bmax.y - bmin.y) * tok::settings_icon_size_ratio;
                  const ImU32 col = ImGui::IsItemHovered() ? tok::Role(tok::col::state_err) : ImGui::GetColorU32(ImGuiCol_TextDisabled);
                  glyph::DrawX(dl, center, iconSize, col);
               }

               if (!g.error.empty())
                  ImGui::TextColored(tok::RoleV4(tok::col::text_err_light_muted), "   %s", g.error.c_str());

               ImGui::PopID();
            }

            if (removeAt >= 0)
            {
               PushUndoCheckpoint();
               globals.erase(globals.begin() + removeAt);
               gPatchDirty = true;
               SaveDefaultExprGlobals();
            }

            ImGui::Spacing();
            if (FormParts::Button(L("Add global"), ImVec2(tok::settings_button_w, 0)))
            {
               PushUndoCheckpoint();
               char name[32];
               snprintf(name, sizeof(name), "g%d", (int)globals.size() + 1);
               globals.push_back({ name, "0", 0.0f, std::string() });
               gPatchDirty = true;
               SaveDefaultExprGlobals();
            }
            FormParts::Inline();
            if (FormParts::Button(L("Presets..."), ImVec2(tok::settings_button_w, 0)))
            {
               ImGui::OpenPopup("ExprPresetsMenuSettings");
            }

            {
               // Anchored under the Presets button, fixed width, scrolls past 320 pt: never covers the globals list.
               const ImVec2 bmin = ImGui::GetItemRectMin();
               ImGui::SetNextWindowPos(ImVec2(bmin.x, ImGui::GetItemRectMax().y + tok::space_1));
               const ImGuiViewport* vp = ImGui::GetMainViewport();
               const float room = vp->Pos.y + vp->Size.y - ImGui::GetItemRectMax().y - tok::space_4;
               ImGui::SetNextWindowSizeConstraints(ImVec2(tok::settings_window_w, 0.0f), ImVec2(tok::settings_window_w, std::clamp(room, tok::settings_window_lo, tok::settings_window_hi)));
            }
            if (MenuParts::BeginPopup("ExprPresetsMenuSettings"))
            {
               constexpr float kNameW = tok::settings_name_w;   // name column; the formula follows, dimmed and clipped
               std::string currentCategory;
               for (const ExprGlobals::Preset& p : ExprGlobals::Presets())
               {
                  if (p.category != currentCategory)
                  {
                     if (!currentCategory.empty())
                        MenuParts::Separator();
                     currentCategory = p.category;
                     ImGui::TextDisabled("%s", currentCategory.c_str());
                  }

                  char itemId[256];
                  snprintf(itemId, sizeof(itemId), "##preset_%s", p.name.c_str());
                  const bool picked = ListRow::Selectable(itemId, false);
                  MenuParts::Wash(ImGui::IsItemHovered(), ImGui::IsItemActive(), false);
                  SettingsParts::PresetRow(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin().x + kNameW, ImGui::GetItemRectMax().x - MenuParts::kTextInset,
                                           p.name.c_str(), p.expr.c_str());
                  if (picked)
                  {
                     PushUndoCheckpoint();
                     bool found = false;
                     for (ExprGlobals::Global& g : globals)
                     {
                        if (g.name == p.name)
                        {
                           g.expr = p.expr;
                           found = true;
                           break;
                        }
                     }
                     if (!found)
                     {
                        globals.push_back({ p.name, p.expr, 0.0f, std::string() });
                     }
                     gPatchDirty = true;
                     SaveDefaultExprGlobals();
                  }
                  if (ImGui::IsItemHovered())
                  {
                     Tip::Show(T("%s\nFormula: %s"), p.description.c_str(), p.expr.c_str());
                  }
               }
               MenuParts::EndPopup();
            }

            FormParts::PopReferenceStyle();
            SectionCard::End();
         }

         // 7. Extensions Tab: optional packs (docs/plans/extensions/README.md)
         if (sTab == 6)
         {
            // Ask the catalog again whenever the tab opens, at most every 5 minutes, so a pack published while
            // Infinite is running shows up without a restart.
            static double sFetchedAt = -1.0e9;
            const double now = ImGui::GetTime();
            if (now - sFetchedAt > 300.0 && Extensions::GetState().busyId.empty())
            {
               sFetchedAt = now;
               Extensions::RefreshCatalog();
            }
            const Extensions::State& ex = Extensions::GetState();
            const bool busy = !ex.busyId.empty() || ex.catalogLoading;

            const float btnW = tok::settings_btn_w; // one action-button width for every row in this tab
            ImGui::Spacing();
            if (!Platform::PluginModeActive() && // the plugin updates with the installer, not in place
                UpdateCheck::GetStatus() == UpdateCheck::Status::UpdateAvailable)
            {
               // Infinite itself: same in-place update as the Check for updates window, surfaced where packs are.
               FormParts::Section(T("Infinite"));
               ImGui::Text(T("Infinite %s is available"), UpdateCheck::ResultVersion().c_str());
               FormParts::Inline(ImGui::GetWindowContentRegionMax().x - btnW);
               if (ActionButton::Draw(L("Update##extApp"), ImVec2(btnW, 0), ActionButton::Kind::Primary))
                  gShowUpdateCheckModal = true;
               Ui::Spacer(Ui::Space::S1);
            }
            FormParts::Section(T("Extensions"));

            auto installedVersion = [&](const std::string& id) -> const std::string*
            {
               for (const auto& kv : ex.installed)
                  if (kv.first == id)
                     return &kv.second;
               return nullptr;
            };

            // One line per pack: [on] name - what it does, and one action on the right only when there is
            // something to do (Install or Update). Turning a pack off keeps it on disk; its nodes just idle.
            bool anyRow = false;
            auto row = [&](const std::string& id, const std::string& name, const std::string& purpose,
                           const Extensions::Pack* offer)
            {
               anyRow = true;
               ImGui::PushID(id.c_str());
               const std::string* have = installedVersion(id);
               const bool update = have && offer && *have != offer->version;
               const bool working = ex.busyId == id;
               const float btnX = ImGui::GetWindowContentRegionMax().x - btnW;
               const float y0 = ImGui::GetCursorPosY();

               // Name, purpose and status share one left edge (the label's), whether or not the pack has its box yet.
               const float labelInd = CheckBox::Size() + tok::space_2;
               const float textX = ImGui::GetCursorPosX() + labelInd;
               if (have)
               {
                  bool on = Extensions::IsEnabled(id);
                  if (FormParts::Checkbox(name.c_str(), &on))
                     Extensions::SetEnabled(id, on);
               }
               else
               {
                  Ui::ColumnAt(textX);
                  ImGui::AlignTextToFramePadding();
                  ImGui::TextUnformatted(name.c_str());
               }
               {
               Ui::Indented under(labelInd);
               if (!purpose.empty())
                  ImGui::TextDisabled("%s", purpose.c_str());
               {
                  char st[160];
                  st[0] = '\0';
                  if (have && update)
                     snprintf(st, sizeof st, T("Installed v%s, v%s available"), have->c_str(), offer->version.c_str());
                  else if (have && offer)
                     snprintf(st, sizeof st, T("Installed v%s, up to date"), have->c_str());
                  else if (have)
                     snprintf(st, sizeof st, T("Installed v%s"), have->c_str());
                  else if (offer && offer->size)
                     snprintf(st, sizeof st, T("v%s, %s download"), offer->version.c_str(), UiFmt::Tr(UiFmt::Bytes((double)offer->size)).c);
                  else if (offer)
                     snprintf(st, sizeof st, T("v%s"), offer->version.c_str());
                  if (st[0])
                     ImGui::TextDisabled("%s", st);
               }
               if (working)
               {
                  Ui::Spacer(Ui::Space::S1);
                  if (ex.progress >= 0.0f)
                     SectionCard::Progress(ex.progress, btnX - ImGui::GetCursorPosX() - tok::space_2);
                  else
                     ImGui::TextDisabled("%s...", T(ex.busyLabel.c_str()));
               }
               {
                  Ui::Aside aside(y0, btnW);   // the action sits top-right beside the name and status
                  if (working && ex.busyLabel == "Downloading")
                  {
                     if (ActionButton::Draw(L("Cancel##extCancel"), ImVec2(btnW, 0)))
                        Extensions::CancelInstall();
                  }
                  else if ((!have || update) && offer)
                  {
                     Ui::BeginDisabled(busy);
                     if (ActionButton::Draw(have ? L("Update##extAct") : L("Install##extAct"), ImVec2(btnW, 0), ActionButton::Kind::Primary))
                        Extensions::InstallAsync(*offer);
                     Ui::EndDisabled();
                  }
               }
               }
               Ui::Spacer(Ui::Space::S1);
               ImGui::PopID();
            };

            // One short name and one line of purpose per pack the app knows, so every row reads the same way.
            // Licence and provenance live in About Infinite, not here. The catalog's text is only for packs
            // this build does not know yet.
            struct PackText { const char* id; const char* name; const char* purpose; };
            static const PackText kPacks[] = {
               { "tracking", I18N_KEY("Tracking"), I18N_KEY("Hand, face and pose tracking from a camera or picture") },
               { "select", I18N_KEY("Select"), I18N_KEY("Select Subject, Object and Depth in 2D") },
               { "matte", I18N_KEY("Hair Matte"), I18N_KEY("Fine hair and fur edges for Select Subject") },
               { "ocr", I18N_KEY("Text Reader"), I18N_KEY("Finds text in a picture for Extract Text") },
               { "inpaint", I18N_KEY("Remove"), I18N_KEY("AI fill for the 2D Remove tool") },
               { "inpaint-clean", I18N_KEY("Remove (Clean)"), I18N_KEY("AI fill for Remove, trained on public-domain pictures") },
               { "upscale", I18N_KEY("Upscale"), I18N_KEY("Sharper Upscale 2x for 2D layers") },
               { "art", I18N_KEY("Line Art and Colour"), I18N_KEY("Photo to Line Art and Colorize for 2D layers") },
               { "pose", I18N_KEY("Pose"), I18N_KEY("Body pose points from a picture") },
            };
            auto known = [&](const std::string& id) -> const PackText*
            {
               for (const PackText& t : kPacks)
                  if (id == t.id)
                     return &t;
               return nullptr;
            };
            for (const Extensions::Pack& pk : ex.catalog)
            {
               const PackText* t = known(pk.id);
               row(pk.id, t ? T(t->name) : pk.name, t ? T(t->purpose) : pk.purpose, &pk);
            }
            for (const auto& kv : ex.installed) // installed from a file, not in the catalog
            {
               bool listed = false;
               for (const Extensions::Pack& pk : ex.catalog)
                  listed = listed || pk.id == kv.first;
               const PackText* t = known(kv.first);
               if (!listed)
                  row(kv.first, t ? T(t->name) : kv.first, t ? T(t->purpose) : std::string(), nullptr);
            }
            if (!anyRow && ex.catalogLoading)
               ImGui::TextDisabled("%s", T("Checking for packs..."));
            else if (!anyRow)
               ImGui::TextDisabled("%s", T("No packs to download right now. You can install one from a file."));

            if (!ex.message.empty() && ex.messageIsError)
               ImGui::TextColored(tok::RoleV4(tok::col::text_err_light_muted), "%s", ex.message.c_str());
            if (!ex.catalogLoaded && !ex.catalogLoading && !ex.catalogError.empty())
               ImGui::TextColored(tok::RoleV4(tok::col::text_err_light_muted), "%s",
                                  T("Can't reach the extension catalog. Check your connection and try again."));
            Ui::Spacer(Ui::Space::S1);
            Ui::BeginDisabled(busy);
            if (FormParts::Button(L("Check for updates##extCheck")))
            {
               sFetchedAt = ImGui::GetTime();
               Extensions::RefreshCatalog();
            }
            Ui::EndDisabled();
            ActionButton::RowNext();
            if (FormParts::Button(L("Install from file...##extFile")))
            {
               const std::string file = Platform::OpenExtensionPackDialog();
               if (!file.empty())
                  Extensions::InstallFileAsync(file);
            }
            SectionCard::End();

         }

         // 8. Plugins Tab
         if (sTab == 7)
         {
            // The browser polls only while its Plugins mode shows.
            gPluginScanner.PollResults();
            ImGui::Spacing();
            FormParts::Section(T("Plugins"));
            DrawPluginScanControls(true);
            FormParts::Section(T("Scanned plugins"));
            DrawPluginManagerList();
            SectionCard::End();
         }

         // 9. Terminal Tab: the Terminal panel, the `infinite` command, the headless engine and the AI skill files.
         if (sTab == 8)
         {
            ImGui::Spacing();
            ImGui::PushTextWrapPos(0.0f);   // no line of the page may be wider than the window
            DrawCliSetupSection();
            ImGui::PopTextWrapPos();

            FormParts::Section(T("Reference"));
            // Review hook: INFINITE_OPENPANELS=...settingsreference scrolls here once (design review shots).
            static bool sRefScrolled = false;
            if (!sRefScrolled)
            {
               sRefScrolled = true;
               const char* o = getenv("INFINITE_OPENPANELS");
               if (o && strstr(o, "settingsreference"))
                  ImGui::SetScrollHereY(0.0f);
            }
            static int sRef = 0;
            // i18n-skip-begin: topic names are the section titles below
            static const char* const kRef[] = { "All topics", "How the chat works", "The Terminal panel", "Commands", "Headless engine" };
            // i18n-skip-end
            // Where a standard install puts the executable on this platform. Never the running copy's
            // own path: that names the user's folders on a page people screenshot.
#if defined(_WIN32)
            const char* const kExe = "& 'C:\\Program Files\\Infinite\\Infinite.exe'";
#elif defined(__APPLE__)
            const char* const kExe = "/Applications/Infinite.app/Contents/MacOS/Infinite";
#else
            const char* const kExe = "/opt/Infinite/Infinite";
#endif
            FormParts::BareCombo("##refTopic", &sRef, kRef, IM_ARRAYSIZE(kRef), FormParts::kControlW);
            Ui::Spacer(Ui::Space::S2);
            LibraryParts::BeginWell("##terminalref", 380.0f);
            FormParts::PushReferenceStyle();
            ImGui::PushTextWrapPos(0.0f);
            if (sRef == 0 || sRef == 1)
            {
               FormParts::Heading(T("How the chat works"));
               ImGui::TextWrapped("%s", T("Each agent is its own command-line program, run for one turn per message in the agent folder. Infinite shows what it prints as the reply. Sign-in stays with the agent; Infinite never sees it."));
               ImGui::TextWrapped("%s", T("Name nodes with @, run commands with /, attach files with +. Every change an agent makes to the patch is listed under its reply, with Undo."));
               ImGui::Spacing();
            }
            if (sRef == 0 || sRef == 2)
            {
               FormParts::Heading(T("The Terminal panel"));
               ImGui::TextWrapped("%s", T("A real shell inside Infinite, opened from the chat header or with Ctrl+`. It starts in the patch's folder, and infinite is on its PATH. Drag a node or file in to type its id or path."));
               ImGui::Spacing();
            }
            if (sRef == 0 || sRef == 3)
            {
               FormParts::Heading(T("Commands"));
               ImGui::TextWrapped("%s", T("infinite alone lists every verb. infinite context prints the open patch, the selection and code errors."));
               // i18n-skip-begin: command vocabulary
               CodeBlock::Draw(
                  "infinite context\n"
                  "infinite graph\n"
                  "infinite add Noise\n"
                  "infinite set 1 scale 3\n"
                  "infinite connect 1 2\n"
                  "infinite shot 1 out.png\n"
                  "infinite undo",
                  "cb_verbs");
               ImGui::TextDisabled("%s", T("Outside the panel:"));
               const std::string outside = std::string(kExe) + " --cli graph";
               CodeBlock::Draw(outside.c_str(), "cb_outside");
               // i18n-skip-end
               ImGui::Spacing();
            }
            if (sRef == 0 || sRef == 4)
            {
               FormParts::Heading(T("Headless engine"));
               ImGui::TextWrapped("%s", T("The same executable renders pictures, video and sound from a .inf patch with no window. The same patch always gives the same output."));
               // i18n-skip-begin: command vocabulary
               const std::string exe(kExe);
               const std::string headless = exe + " --frame hello.inf 0 pics/\n" + exe + " --render hello.inf hello.mp4 --duration 4 --fps 30";
               CodeBlock::Draw(headless.c_str(), "cb_headless");
#if !defined(_WIN32) && !defined(__APPLE__)
               ImGui::TextDisabled("%s", T("xvfb-run -a ..."));
#endif
               // i18n-skip-end
               ImGui::Spacing();
            }
            ImGui::PopTextWrapPos();
            FormParts::PopReferenceStyle();
            LibraryParts::EndWell();
            SectionCard::End();
         }

         // 11. "3D View" Tab: the user's viewport habits, the same in every patch (gView3DPrefs).
         if (sTab == 10)
         {
            View3DPrefs& v = gView3DPrefs;
            auto saved = [] { if (ImGui::IsItemDeactivatedAfterEdit()) SaveWorkspaceSettings(); };
            ImGui::Spacing();
            FormParts::Section(T("Viewport"));
            {
               const std::string items = std::string(T("Off")) + '\0' + T("Simple axes") + '\0' + T("Navigation") + '\0';
               if (FormParts::Combo(L("Mini axes"), &v.miniAxes, items.c_str()))
                  SaveWorkspaceSettings();
            }
            FormParts::SliderFloat(L("Mini axes size"), &v.miniSize, params::settings::mini_size_lo, params::settings::mini_size_hi, UiFmt::Spec::F0);
            saved();
            FormParts::SliderFloat(L("Mini axes brightness"), &v.miniBright, 0.0f, 1.0f, UiFmt::Spec::F2);
            saved();
            FormParts::SliderFloat(L("Navigation gizmo size"), &v.gizmoNavSize, params::settings::gizmo_nav_size_lo, params::settings::gizmo_nav_size_hi, UiFmt::Spec::F0);
            saved();
            FormParts::SliderFloat(L("Transform gizmo size"), &v.gizmoSize, params::settings::gizmo_size_lo, params::settings::gizmo_size_hi, UiFmt::Spec::F0);
            saved();
            SectionCard::End();
            ImGui::Spacing();
            FormParts::Section(T("Navigation"));
            FormParts::SliderFloat(L("Smooth view"), &v.smoothTime, 0.0f, 1.0f, UiFmt::Sec, params::settings::smooth_time_def);
            saved();
            FormParts::SliderFloat(L("Rotation step"), &v.rotStep, params::settings::rot_step_lo, params::settings::rot_step_hi, UiFmt::Spec::F0);
            saved();
            FormParts::SliderFloat(L("Orbit sensitivity"), &v.orbitSens, params::settings::orbit_sens_lo, params::settings::orbit_sens_hi, UiFmt::Spec::F2);
            saved();
            if (FormParts::Switch(L("Auto perspective"), &v.autoPerspective))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Continuous grab"), &v.continuousGrab))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Zoom to mouse"), &v.zoomToMouse))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Orbit around selection"), &v.orbitSelection))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Invert zoom direction"), &v.invertZoom))
               SaveWorkspaceSettings();
            {
               const std::string rot = std::string(T("Turntable")) + '\0' + T("Trackball") + '\0';
               if (FormParts::Combo(L("Orbit method"), &v.rotateMethod, rot.c_str()))
                  SaveWorkspaceSettings();
               const std::string zm = std::string(T("Continue")) + '\0' + T("Dolly") + '\0' + T("Scale") + '\0';
               if (FormParts::Combo(L("Zoom drag (Ctrl + middle)"), &v.zoomMethod, zm.c_str()))
                  SaveWorkspaceSettings();
               const std::string ax = std::string(T("Vertical")) + '\0' + T("Horizontal") + '\0';
               if (FormParts::Combo(L("Zoom drag axis"), &v.zoomAxis, ax.c_str()))
                  SaveWorkspaceSettings();
            }
            if (FormParts::Switch(L("Orbit around the item under the mouse"), &v.depthNavigate))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Natural trackpad scrolling"), &v.naturalScroll))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Typed values are expressions"), &v.numericAdvanced))
               SaveWorkspaceSettings();
            SectionCard::End();
            ImGui::Spacing();
            FormParts::Section(T("Duplicate Data"));
            if (FormParts::Switch(L("Copy surfaces"), &v.dupSurface))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Copy cameras"), &v.dupCamera))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Copy lights"), &v.dupLight))
               SaveWorkspaceSettings();
            if (FormParts::Switch(L("Copy point clouds"), &v.dupPoints))
               SaveWorkspaceSettings();
            SectionCard::End();
            ImGui::Spacing();
            FormParts::Section(T("Fly"));
            if (FormParts::Switch(L("Fly with gravity"), &v.walkGravity))
               SaveWorkspaceSettings();
            FormParts::SliderFloat(L("Fly speed"), &v.walkSpeed, params::settings::walk_speed_lo, params::settings::walk_speed_hi, UiFmt::Spec::F2);
            saved();
            FormParts::SliderFloat(L("Eye height"), &v.walkHeight, params::settings::walk_height_lo, params::settings::walk_height_hi, UiFmt::Spec::F2);
            saved();
            {
               ImGuiIO& mio = ImGui::GetIO();
               FormParts::SliderFloat(L("Drag threshold"), &mio.MouseDragThreshold, params::settings::drag_threshold_lo, params::settings::drag_threshold_hi, UiFmt::Spec::F0);
               saved();
               FormParts::SliderFloat(L("Double-click time"), &mio.MouseDoubleClickTime, params::settings::double_click_lo, params::settings::double_click_hi, UiFmt::Spec::F2);
               saved();
            }
            if (FormParts::Switch(L("Drag moves at once"), &v.dragImmediately))
               SaveWorkspaceSettings();
            FormParts::SliderFloat(L("Pen drag threshold"), &v.dragTablet, params::settings::drag_threshold_lo, params::settings::drag_threshold_hi, UiFmt::Spec::F0);
            saved();
            FormParts::SliderFloat(L("Pen full pressure at"), &v.pressureMax, params::settings::pressure_max_lo, 1.0f, UiFmt::Spec::F2);
            saved();
            FormParts::SliderFloat(L("Pen softness"), &v.pressureSoft, -1.0f, 1.0f, UiFmt::Spec::F2);
            saved();
            SectionCard::End();
         }

         // 10. "Infinite as VST3/AU" Tab: in the app, install the VST3/AU plugins; inside a DAW, who owns time.
         if (sTab == 9)
         {
            if (Platform::PluginModeActive())
            {
               // Who owns time inside the DAW (Transport::SetHostSync). Play and stop always follow the DAW.
               ImGui::Spacing();
               FormParts::Section(T("DAW sync"));
               Transport& tr = Transport::Instance();
               bool ownTempo = tr.OwnTempo(), ownHead = tr.OwnPlayhead(), ownLoop = tr.OwnLoop();
               const std::string items = std::string(T("DAW")) + '\0' + "Infinite" + '\0';
               int tempo = ownTempo ? 1 : 0, head = ownHead ? 1 : 0, loop = ownLoop ? 1 : 0;
               bool changed = FormParts::Combo(L("Tempo"), &tempo, items.c_str());
               Ui::BeginDisabled(tempo == 1);
               changed |= FormParts::Combo(L("Playhead"), &head, items.c_str());
               Ui::EndDisabled();
               Ui::BeginDisabled(tempo == 1 || head == 0);
               changed |= FormParts::Combo(L("Loop"), &loop, items.c_str());
               Ui::EndDisabled();
               if (changed)
               {
                  tr.SetHostSync(tempo == 1, head == 1, loop == 1);
                  SaveWorkspaceSettings();
               }
               ImGui::Spacing();
               FormParts::Section(T("Undo"));
               ImGui::TextWrapped("%s", T("Undo inside Infinite steps back through what you did here. Undo in the DAW brings the whole plugin back as it was, recordings included."));
            }
            if (!Platform::PluginModeActive())
            {
               ImGui::Spacing();
               DrawDawPluginSection();
            }
            SectionCard::End();
         }

         // 12. "Keys" Tab: every row of kShortcuts, searchable.
         if (sTab == 11)
         {
            DrawShortcutsTableBody("settings_");
         }

      }

      SectionCard::EndWindow();
      EndChildSafe();
      FormParts::WindowEdge();
      FloatingWindow::End();
   }


   // Rebuilds the live graph from a snapshot - shared by LoadPatchFrom (from
   // disk) and Undo/Redo (from the in-memory stacks). Callers decide what
   // happens to gPatchPath/gUndoStack/gRedoStack afterwards; a loaded file is
   // a new document boundary, an undo is not.
   void NoteGraphEditedForLiveIssues();
}
