// Keymap: the one table of keyboard shortcuts (owner 2026-11-24, internal/plans/ui-control-catalogue.md section 7).
// Every shortcut is an Act with one chord. A handler asks Keymap::Pressed(Act::X); who may act (typing in a field,
// a docked panel holding the keys) stays at the call site, so panel shortcuts win over app-wide ones exactly as
// before. Not in the map: text editing inside a field and modal Esc / Enter (they go through the focus helpers).
// Keymap::Text(Act::X) gives the chord as menu text ("⌘C" on macOS, "Ctrl+C" elsewhere).
// Ratchet rule key_checks counts raw IsKeyPressed(ImGuiKey_...) outside this file; it only goes down.
// Panel call sites moved by tools/design/keymap_migrate.py use KeyPressed and keep their own modifier gating.
#pragma once
#include <cstdio>
#include "imgui.h"
#include "imgui_internal.h" // IsKeyPressed with an owner (NextField)

namespace Keymap
{
   // Which modifiers a chord needs. "Cmd" is Cmd on macOS and Ctrl elsewhere (io.KeyCtrl || io.KeySuper, as the
   // handlers always read it). Alt is ignored unless named.
   enum class Mod : unsigned char
   {
      None,       // no Cmd, no Shift
      Shift,      // Shift without Cmd
      Cmd,        // Cmd without Shift
      CmdShift,   // Cmd and Shift
      CmdAny,     // Cmd, Shift either way
      ShiftOrCmd, // Shift or Cmd (either one)
      NoCmd,      // no Cmd, Shift either way
      Term,       // the terminal chord: physical Cmd on macOS, Ctrl elsewhere, nothing else held
      Any,        // modifiers not checked
      Plain,      // no Cmd, no Shift, no Alt
      ShiftPlain, // Shift, no Cmd, no Alt
      CmdPlain,   // Cmd, no Shift, no Alt
      AltNoCmd,   // Alt without Cmd
      NoCmdNoAlt, // no Cmd, no Alt, Shift either way
      CmdXorShift,// Cmd or Shift but not both, no Alt
      Ctrl,       // the physical Ctrl key (Ctrl+Y redo)
      ChordCmd,   // ImGui's exact chord ImGuiMod_Ctrl + key (nothing else held)
      CmdShiftPlain, // Cmd and Shift, no Alt
      CmdAlt,     // Cmd and Alt, no Shift
      CmdShiftAlt,// Cmd, Shift and Alt
   };

   enum class Act : int
   {
      // app-wide (StageKeyboard)
      AddComment, TogglePlay, ShowLock, Panic, ShowNext, ShowPrev,
      ViewportPanel, ModMatrixPanel, MixerPanel, PerfPanel, ArrangePanel, SessionPanel, HistoryPanel, SampleStudioPanel,
      Terminal, PianoRollPanel, DrumPanel, CurveEditorPanel, FieldPatcherPanel, View3DPanel, View2DPanel,
      FitView, NodePicker, ShowParams, AudioEngine, Mute, Delete, DeleteAlt, DeleteShift, Duplicate, Group, Ungroup, FoldGroup,
      Bypass, Cut, Copy, Paste,
      // shared by the canvas and the panels (each panel gates its own call, so the focused panel wins)
      Undo, Redo, RedoAlt, SelectAll, SelectAllCmd, Split, Rename, FitViewF, ZoomIn, ZoomInPad, ZoomInPlus, ZoomOut, ZoomOutPad,
      DeleteX, ToolSelect, ToolBlade, ToolHand,
      // app (StagePresent, FindOverlay, Musical Typing, Chat)
      Settings, UiScaleUp, UiScaleDown, Save, Open, New, Find, OctaveDown, OctaveUp, CopyText,
      // a right click at the pointer, for a trackpad or pen with no right button (PointerEmulation.h)
      ContextMenu, ContextMenuF10,
      // canvas keyboard focus (StageLinks)
      NodeHelp, UngroupU,
      // Timeline (ArrangePanel)
      TlAddVideoTrack, TlAddAudioTrack, TlToggleEnabled, TlToggleEnabledPad, TlMarker, TlToolTrim, TlToolRange,
      TlToolZoom, TlToolPencil, TlLoop, TlLoopIn, TlLoopOut, TlPrevMarker, TlNextMarker, TlNudgeLeft, TlNudgeRight,
      TlStart, TlEnd,
      // Sample Studio
      SsZoomSelection, SsPrevSlice, SsNextSlice, SsJoin, SsAudition, SsMute, SsSolo, SsReverse, SsRecord,
      // Curve Editor
      CeSnap, CeQuantise, CeNext, CeInterp1, CeInterp2, CeInterp3, CeInterp4, CeInterp5,
      // 2D View (View2DPanel: its key handler and its menus both read these rows)
      V2Fill, V2DuplicateLayer, V2DuplicateLayerD, V2Rename, V2MergeDown, V2MergeVisible, V2StampDown,
      V2StampVisible, V2CopyMerged, V2LayerViaCut, V2Copy, V2Cut, V2Paste, V2Group, V2Ungroup, V2ClipMask,
      V2SendBackward, V2SendToBack, V2BringForward, V2BringToFront, V2TypeBigger, V2TypeSmaller, V2SelectAll,
      V2FillWindow, V2FreeTransform, V2RenderImage, V2RenderAnim, V2ResetRotation, V2Fit, V2ActualPixels,
      V2Deselect, V2InvertSelection, V2InvertMask, V2Grid, V2Rulers, V2Guides, V2Snap, V2QuickMask, V2MaskView,
      V2SwapColours, V2DefaultColours,
      // 3D View selection growing (Blender's Select More / Less / Parent / Child)
      V3SelectMore, V3SelectMorePad, V3SelectLess, V3SelectLessPad, V3SelectParent, V3SelectChild,
      V3FramePrev, V3FrameNext, V3JumpBack, V3JumpForward, V3DuplicateLinked, V3FullArea, V3ClipRegion,
      // 3D View Scene list (Blender's Outliner tree keys)
      V3ListOpenAll, V3ListHierarchy, V3ListOpenLevel, V3ListCloseLevel, V3ListPageUp, V3ListPageDown,
      Count
   };

   struct Bind
   {
      Act act;
      ImGuiKey key;
      Mod mod;
      const char* area;   // the kShortcuts category in HelpWindows.cpp
      const char* name;   // the action as the help table names it
   };

   inline const Bind& Of(Act a)
   {
      static const Bind kRows[] = {
         { Act::AddComment, ImGuiKey_Slash, Mod::None, "Canvas", "Add Comment" },
         { Act::TogglePlay, ImGuiKey_Space, Mod::None, "Transport", "Play / Pause" },
         { Act::ShowLock, ImGuiKey_L, Mod::CmdShift, "Performance", "Show Lock" },
         { Act::Panic, ImGuiKey_Period, Mod::Cmd, "Performance", "Panic" },
         { Act::ShowNext, ImGuiKey_PageDown, Mod::NoCmd, "Performance", "Next / Previous Show Patch" },
         { Act::ShowPrev, ImGuiKey_PageUp, Mod::NoCmd, "Performance", "Next / Previous Show Patch" },
         { Act::ViewportPanel, ImGuiKey_V, Mod::Shift, "Panels", "Viewport" },
         { Act::ModMatrixPanel, ImGuiKey_M, Mod::Shift, "Panels", "Modulation Matrix" },
         { Act::MixerPanel, ImGuiKey_L, Mod::Shift, "Panels", "Mixer" },
         { Act::PerfPanel, ImGuiKey_P, Mod::Shift, "Panels", "Performance Matrix" },
         { Act::ArrangePanel, ImGuiKey_T, Mod::Shift, "Panels", "Timeline" },
         { Act::SessionPanel, ImGuiKey_S, Mod::Shift, "Panels", "Session" },
         { Act::HistoryPanel, ImGuiKey_U, Mod::Shift, "Panels", "History" },
         { Act::SampleStudioPanel, ImGuiKey_W, Mod::Shift, "Panels", "Sample Studio" },
         { Act::Terminal, ImGuiKey_GraveAccent, Mod::Term, "Panels", "Terminal" },
         { Act::PianoRollPanel, ImGuiKey_R, Mod::Shift, "Panels", "Piano Roll" },
         { Act::DrumPanel, ImGuiKey_J, Mod::Shift, "Panels", "Drums" },
         { Act::CurveEditorPanel, ImGuiKey_E, Mod::Shift, "Panels", "Curve Editor" },
         { Act::FieldPatcherPanel, ImGuiKey_F, Mod::Shift, "Panels", "Field Patcher" },
         { Act::View3DPanel, ImGuiKey_3, Mod::Shift, "Panels", "3D View" },
         { Act::View2DPanel, ImGuiKey_2, Mod::Shift, "Panels", "2D View" },
         { Act::FitView, ImGuiKey_Y, Mod::Shift, "Canvas", "Fit View" },
         { Act::NodePicker, ImGuiKey_N, Mod::Shift, "Canvas", "Node Picker" },
         { Act::ShowParams, ImGuiKey_H, Mod::Shift, "Canvas", "Show / Hide Params" },
         { Act::AudioEngine, ImGuiKey_K, Mod::Shift, "Transport", "Start / Stop Audio" },
         { Act::Mute, ImGuiKey_X, Mod::None, "Canvas", "Mute" },
         { Act::Delete, ImGuiKey_Delete, Mod::Any, "Canvas", "Delete" },
         { Act::DeleteAlt, ImGuiKey_Backspace, Mod::Any, "Canvas", "Delete" },
         { Act::DeleteShift, ImGuiKey_X, Mod::Shift, "Canvas", "Delete" },
         { Act::Duplicate, ImGuiKey_D, Mod::ShiftOrCmd, "Canvas", "Duplicate" },
         { Act::Group, ImGuiKey_G, Mod::Cmd, "Canvas", "Group" },
         { Act::Ungroup, ImGuiKey_G, Mod::CmdShift, "Canvas", "Ungroup" },
         { Act::FoldGroup, ImGuiKey_G, Mod::Shift, "Canvas", "Collapse / Expand Group" },
         { Act::Bypass, ImGuiKey_B, Mod::None, "Canvas", "Bypass" },
         { Act::Cut, ImGuiKey_X, Mod::CmdAny, "Canvas", "Cut" },
         { Act::Copy, ImGuiKey_C, Mod::CmdAny, "Canvas", "Copy" },
         { Act::Paste, ImGuiKey_V, Mod::CmdAny, "Canvas", "Paste" },
         { Act::Undo, ImGuiKey_Z, Mod::Cmd, "App", "Undo" },
         { Act::Redo, ImGuiKey_Z, Mod::CmdShift, "App", "Redo" },
         { Act::RedoAlt, ImGuiKey_Y, Mod::Ctrl, "App", "Redo" },
         { Act::SelectAll, ImGuiKey_A, Mod::ShiftOrCmd, "Canvas", "Select All" },
         { Act::SelectAllCmd, ImGuiKey_A, Mod::CmdAny, "App", "Select All" },
         { Act::Split, ImGuiKey_E, Mod::CmdAny, "Timeline", "Split" },
         { Act::Rename, ImGuiKey_R, Mod::Cmd, "App", "Rename" },
         { Act::FitViewF, ImGuiKey_F, Mod::Plain, "Canvas", "Fit View" },
         { Act::ZoomIn, ImGuiKey_Equal, Mod::Plain, "App", "Zoom In" },
         { Act::ZoomInPad, ImGuiKey_KeypadAdd, Mod::None, "App", "Zoom In" },
         { Act::ZoomInPlus, ImGuiKey_Equal, Mod::ShiftPlain, "App", "Zoom In" },   // + is Shift+= on most layouts
         { Act::ZoomOut, ImGuiKey_Minus, Mod::Plain, "App", "Zoom Out" },
         { Act::ZoomOutPad, ImGuiKey_KeypadSubtract, Mod::None, "App", "Zoom Out" },
         { Act::DeleteX, ImGuiKey_X, Mod::NoCmd, "3D View", "Delete" },
         { Act::ToolSelect, ImGuiKey_A, Mod::Plain, "Timeline", "Select Tool" },
         { Act::ToolBlade, ImGuiKey_B, Mod::Plain, "Timeline", "Blade Tool" },
         { Act::ToolHand, ImGuiKey_H, Mod::Plain, "Timeline", "Hand Tool" },
         { Act::Settings, ImGuiKey_0, Mod::Cmd, "App", "Settings" },
         { Act::UiScaleUp, ImGuiKey_Equal, Mod::Cmd, "App", "UI Scale Up" },
         { Act::UiScaleDown, ImGuiKey_Minus, Mod::Cmd, "App", "UI Scale Down" },
         { Act::Save, ImGuiKey_S, Mod::CmdAny, "File", "Save / Save As" },
         { Act::Open, ImGuiKey_O, Mod::Cmd, "File", "Open" },
         { Act::New, ImGuiKey_N, Mod::Cmd, "File", "New" },
         { Act::Find, ImGuiKey_F, Mod::CmdPlain, "Canvas", "Find" },
         { Act::OctaveDown, ImGuiKey_Minus, Mod::None, "Musical Typing", "Octave Down" },
         { Act::OctaveUp, ImGuiKey_Equal, Mod::None, "Musical Typing", "Octave Up" },
         { Act::CopyText, ImGuiKey_C, Mod::ChordCmd, "Chat", "Copy" },
         { Act::ContextMenu, ImGuiKey_Menu, Mod::None, "App", "Context Menu" },
         { Act::ContextMenuF10, ImGuiKey_F10, Mod::Shift, "App", "Context Menu" },
         { Act::NodeHelp, ImGuiKey_H, Mod::Plain, "Canvas", "Node Help" },
         { Act::UngroupU, ImGuiKey_U, Mod::CmdPlain, "Canvas", "Ungroup" },
         { Act::TlAddVideoTrack, ImGuiKey_J, Mod::ShiftPlain, "Timeline", "Add Video Track" },
         { Act::TlAddAudioTrack, ImGuiKey_K, Mod::ShiftPlain, "Timeline", "Add Audio Track" },
         { Act::TlToggleEnabled, ImGuiKey_0, Mod::NoCmdNoAlt, "Timeline", "Enable / Disable" },
         { Act::TlToggleEnabledPad, ImGuiKey_Keypad0, Mod::NoCmdNoAlt, "Timeline", "Enable / Disable" },
         { Act::TlMarker, ImGuiKey_M, Mod::Plain, "Timeline", "Add Marker" },
         { Act::TlToolTrim, ImGuiKey_T, Mod::Plain, "Timeline", "Trim Tool" },
         { Act::TlToolRange, ImGuiKey_R, Mod::Plain, "Timeline", "Range Tool" },
         { Act::TlToolZoom, ImGuiKey_Z, Mod::Plain, "Timeline", "Zoom Tool" },
         { Act::TlToolPencil, ImGuiKey_P, Mod::Plain, "Timeline", "Pencil Tool" },
         { Act::TlLoop, ImGuiKey_L, Mod::CmdPlain, "Timeline", "Loop On / Off" },
         { Act::TlLoopIn, ImGuiKey_I, Mod::Plain, "Timeline", "Loop Start" },
         { Act::TlLoopOut, ImGuiKey_O, Mod::Plain, "Timeline", "Loop End" },
         { Act::TlPrevMarker, ImGuiKey_LeftArrow, Mod::AltNoCmd, "Timeline", "Previous Marker" },
         { Act::TlNextMarker, ImGuiKey_RightArrow, Mod::AltNoCmd, "Timeline", "Next Marker" },
         { Act::TlNudgeLeft, ImGuiKey_LeftArrow, Mod::Plain, "Timeline", "Nudge Left" },
         { Act::TlNudgeRight, ImGuiKey_RightArrow, Mod::Plain, "Timeline", "Nudge Right" },
         { Act::TlStart, ImGuiKey_Home, Mod::Plain, "Timeline", "Go to Start" },
         { Act::TlEnd, ImGuiKey_End, Mod::Plain, "Timeline", "Go to End" },
         { Act::SsZoomSelection, ImGuiKey_Z, Mod::NoCmd, "Sample Studio", "Zoom to Selection" },
         { Act::SsPrevSlice, ImGuiKey_LeftArrow, Mod::NoCmd, "Sample Studio", "Previous Slice" },
         { Act::SsNextSlice, ImGuiKey_RightArrow, Mod::NoCmd, "Sample Studio", "Next Slice" },
         { Act::SsJoin, ImGuiKey_J, Mod::Plain, "Sample Studio", "Join" },
         { Act::SsAudition, ImGuiKey_Q, Mod::Plain, "Sample Studio", "Audition" },
         { Act::SsMute, ImGuiKey_M, Mod::Plain, "Sample Studio", "Mute" },
         { Act::SsSolo, ImGuiKey_S, Mod::Plain, "Sample Studio", "Solo" },
         { Act::SsReverse, ImGuiKey_V, Mod::Plain, "Sample Studio", "Reverse" },
         { Act::SsRecord, ImGuiKey_R, Mod::Plain, "Sample Studio", "Record" },
         { Act::CeSnap, ImGuiKey_G, Mod::Plain, "Curve Editor", "Snap" },
         { Act::CeQuantise, ImGuiKey_Q, Mod::Plain, "Curve Editor", "Quantise" },
         { Act::CeNext, ImGuiKey_N, Mod::Plain, "Curve Editor", "Next Preset / Side Panel" },
         { Act::CeInterp1, ImGuiKey_1, Mod::NoCmdNoAlt, "Curve Editor", "Interpolation 1" },
         { Act::CeInterp2, ImGuiKey_2, Mod::NoCmdNoAlt, "Curve Editor", "Interpolation 2" },
         { Act::CeInterp3, ImGuiKey_3, Mod::NoCmdNoAlt, "Curve Editor", "Interpolation 3" },
         { Act::CeInterp4, ImGuiKey_4, Mod::NoCmdNoAlt, "Curve Editor", "Interpolation 4" },
         { Act::CeInterp5, ImGuiKey_5, Mod::NoCmdNoAlt, "Curve Editor", "Interpolation 5" },
         { Act::V2Fill, ImGuiKey_F5, Mod::Shift, "2D View", "Fill" },
         { Act::V2DuplicateLayer, ImGuiKey_J, Mod::Cmd, "2D View", "Duplicate Layer" },
         { Act::V2DuplicateLayerD, ImGuiKey_D, Mod::ShiftPlain, "2D View", "Duplicate Layer" },
         { Act::V2Rename, ImGuiKey_R, Mod::CmdPlain, "2D View", "Rename" },
         { Act::V2MergeDown, ImGuiKey_E, Mod::CmdPlain, "2D View", "Merge Down" },
         { Act::V2MergeVisible, ImGuiKey_E, Mod::CmdShiftPlain, "2D View", "Merge Visible" },
         { Act::V2StampDown, ImGuiKey_E, Mod::CmdAlt, "2D View", "Stamp Down" },
         { Act::V2StampVisible, ImGuiKey_E, Mod::CmdShiftAlt, "2D View", "Stamp Visible" },
         { Act::V2CopyMerged, ImGuiKey_C, Mod::CmdShiftPlain, "2D View", "Copy Merged" },
         { Act::V2LayerViaCut, ImGuiKey_J, Mod::CmdShift, "2D View", "Layer via Cut" },
         { Act::V2Copy, ImGuiKey_C, Mod::Cmd, "2D View", "Copy" },
         { Act::V2Cut, ImGuiKey_X, Mod::Cmd, "2D View", "Cut" },
         { Act::V2Paste, ImGuiKey_V, Mod::Cmd, "2D View", "Paste" },
         { Act::V2Group, ImGuiKey_G, Mod::CmdPlain, "2D View", "Group" },
         { Act::V2Ungroup, ImGuiKey_G, Mod::CmdShift, "2D View", "Ungroup" },
         { Act::V2ClipMask, ImGuiKey_G, Mod::CmdAlt, "2D View", "Clipping Mask" },
         { Act::V2SendBackward, ImGuiKey_LeftBracket, Mod::Cmd, "2D View", "Send Backward" },
         { Act::V2SendToBack, ImGuiKey_LeftBracket, Mod::CmdShift, "2D View", "Send to Back" },
         { Act::V2BringForward, ImGuiKey_RightBracket, Mod::Cmd, "2D View", "Bring Forward" },
         { Act::V2BringToFront, ImGuiKey_RightBracket, Mod::CmdShift, "2D View", "Bring to Front" },
         { Act::V2TypeBigger, ImGuiKey_Period, Mod::CmdShift, "2D View", "Increase Type Size" },
         { Act::V2TypeSmaller, ImGuiKey_Comma, Mod::CmdShift, "2D View", "Decrease Type Size" },
         { Act::V2SelectAll, ImGuiKey_A, Mod::CmdAny, "2D View", "Select All" },
         { Act::V2FillWindow, ImGuiKey_F, Mod::CmdShift, "2D View", "Fill the Window" },
         { Act::V2FreeTransform, ImGuiKey_T, Mod::Cmd, "2D View", "Free Transform" },
         { Act::V2RenderImage, ImGuiKey_F12, Mod::NoCmd, "2D View", "Render Image" },
         { Act::V2RenderAnim, ImGuiKey_F12, Mod::CmdAny, "2D View", "Render Animation" },
         { Act::V2ResetRotation, ImGuiKey_0, Mod::CmdShift, "2D View", "Reset Rotation" },
         { Act::V2Fit, ImGuiKey_0, Mod::Cmd, "2D View", "Fit on Screen" },
         { Act::V2ActualPixels, ImGuiKey_1, Mod::CmdAny, "2D View", "Actual Pixels" },
         { Act::V2Deselect, ImGuiKey_D, Mod::Cmd, "2D View", "Deselect" },
         { Act::V2InvertSelection, ImGuiKey_I, Mod::CmdShift, "2D View", "Invert Selection" },
         { Act::V2InvertMask, ImGuiKey_I, Mod::Cmd, "2D View", "Invert Mask" },
         { Act::V2Grid, ImGuiKey_Apostrophe, Mod::Cmd, "2D View", "Grid" },
         { Act::V2Rulers, ImGuiKey_R, Mod::CmdShift, "2D View", "Rulers" },
         { Act::V2Guides, ImGuiKey_Semicolon, Mod::Cmd, "2D View", "Guides" },
         { Act::V2Snap, ImGuiKey_Semicolon, Mod::CmdShift, "2D View", "Snap" },
         { Act::V2QuickMask, ImGuiKey_Q, Mod::None, "2D View", "Quick Mask" },
         { Act::V2MaskView, ImGuiKey_Backslash, Mod::None, "2D View", "Show Mask Overlay" },
         { Act::V2SwapColours, ImGuiKey_X, Mod::None, "2D View", "Swap Colours" },
         { Act::V2DefaultColours, ImGuiKey_D, Mod::None, "2D View", "Default Colours" },
         { Act::V3SelectMore, ImGuiKey_Equal, Mod::CmdPlain, "3D View", "Select More / Less" },
         { Act::V3SelectMorePad, ImGuiKey_KeypadAdd, Mod::CmdPlain, "3D View", "Select More / Less" },
         { Act::V3SelectLess, ImGuiKey_Minus, Mod::CmdPlain, "3D View", "Select More / Less" },
         { Act::V3SelectLessPad, ImGuiKey_KeypadSubtract, Mod::CmdPlain, "3D View", "Select More / Less" },
         { Act::V3SelectParent, ImGuiKey_LeftBracket, Mod::NoCmdNoAlt, "3D View", "Select Parent / Child" },
         { Act::V3SelectChild, ImGuiKey_RightBracket, Mod::NoCmdNoAlt, "3D View", "Select Parent / Child" },
         { Act::V3FullArea, ImGuiKey_Space, Mod::CmdAlt, "3D View", "Toggle Fullscreen Area" },
         { Act::V3ClipRegion, ImGuiKey_B, Mod::AltNoCmd, "3D View", "Clipping Region" },
         { Act::V3FramePrev, ImGuiKey_LeftArrow, Mod::Plain, "3D View", "Previous / Next Frame" },
         { Act::V3FrameNext, ImGuiKey_RightArrow, Mod::Plain, "3D View", "Previous / Next Frame" },
         { Act::V3JumpBack, ImGuiKey_DownArrow, Mod::Plain, "3D View", "Jump Back / Forward" },
         { Act::V3JumpForward, ImGuiKey_UpArrow, Mod::Plain, "3D View", "Jump Back / Forward" },
         { Act::V3DuplicateLinked, ImGuiKey_D, Mod::AltNoCmd, "3D View", "Duplicate Linked" },
         { Act::V3ListOpenAll, ImGuiKey_A, Mod::ShiftPlain, "3D View", "Scene List: Expand / Collapse All" },
         { Act::V3ListHierarchy, ImGuiKey_Home, Mod::Plain, "3D View", "Scene List: Show Hierarchy" },
         { Act::V3ListOpenLevel, ImGuiKey_KeypadAdd, Mod::Plain, "3D View", "Scene List: Open / Close One Level" },
         { Act::V3ListCloseLevel, ImGuiKey_KeypadSubtract, Mod::Plain, "3D View", "Scene List: Open / Close One Level" },
         { Act::V3ListPageUp, ImGuiKey_PageUp, Mod::Plain, "3D View", "Scene List: Page Up / Down" },
         { Act::V3ListPageDown, ImGuiKey_PageDown, Mod::Plain, "3D View", "Scene List: Page Up / Down" },
      };
      static_assert(sizeof kRows / sizeof kRows[0] == (size_t)Act::Count, "Keymap: one row per Act");
      // Rows can be in any order: look each Act up once.
      struct Index
      {
         const Bind* at[(int)Act::Count] = {};
         Index()
         {
            for (const Bind& b : kRows)
               at[(int)b.act] = &b;
         }
      };
      static const Index kIndex;
      return *kIndex.at[(int)a];
   }

   // The modifier rule against given modifier states. A panel that folds a test switch into its own `cmd` (the 2D
   // View's self-test Cmd) passes its flags; Term and Ctrl always read the physical keys.
   inline bool ModsMatch(Mod m, bool cmd, bool shift, bool alt)
   {
      const ImGuiIO& io = ImGui::GetIO();
      switch (m)
      {
      case Mod::None: return !cmd && !shift;
      case Mod::Shift: return !cmd && shift;
      case Mod::Cmd: return cmd && !shift;
      case Mod::CmdShift: return cmd && shift;
      case Mod::CmdAny: return cmd;
      case Mod::ShiftOrCmd: return shift || cmd;
      case Mod::NoCmd: return !cmd;
#if defined(__APPLE__)
      case Mod::Term: return io.KeySuper && !io.KeyCtrl && !shift && !alt;
#else
      case Mod::Term: return io.KeyCtrl && !shift && !alt;
#endif
      case Mod::Any: return true;
      case Mod::Plain: return !cmd && !shift && !alt;
      case Mod::ShiftPlain: return !cmd && shift && !alt;
      case Mod::CmdPlain: return cmd && !shift && !alt;
      case Mod::AltNoCmd: return alt && !cmd;
      case Mod::NoCmdNoAlt: return !cmd && !alt;
      case Mod::CmdXorShift: return (cmd ? !shift : shift) && !alt;
      case Mod::Ctrl: return io.KeyCtrl;
      case Mod::ChordCmd: return true; // Pressed() asks ImGui for the exact chord
      case Mod::CmdShiftPlain: return cmd && shift && !alt;
      case Mod::CmdAlt: return cmd && alt && !shift;
      case Mod::CmdShiftAlt: return cmd && shift && alt;
      }
      return false;
   }

   inline bool ModsMatch(Mod m)
   {
      const ImGuiIO& io = ImGui::GetIO();
      return ModsMatch(m, io.KeyCtrl || io.KeySuper, io.KeyShift, io.KeyAlt);
   }

   // The shortcut an agent is pressing (Act::Count = none): the handlers then see that one chord and no other.
   inline int& AgentPress() { static int a = (int)Act::Count; return a; }

   // The chord went down this frame against the caller's own modifier flags (see ModsMatch above).
   inline bool PressedWith(Act a, bool cmd, bool shift, bool alt, bool repeat = false);

   // The chord went down this frame (no key repeat unless asked).
   inline bool Pressed(Act a, bool repeat = false)
   {
      if (AgentPress() != (int)Act::Count)
         return AgentPress() == (int)a;
      const Bind& b = Of(a);
      if (b.mod == Mod::ChordCmd)
         return ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | b.key); // no repeat, as ImGui's chord check
      return ModsMatch(b.mod) && ImGui::IsKeyPressed(b.key, repeat);
   }
   inline bool PressedWith(Act a, bool cmd, bool shift, bool alt, bool repeat)
   {
      if (AgentPress() != (int)Act::Count)
         return AgentPress() == (int)a;
      const Bind& b = Of(a);
      return ModsMatch(b.mod, cmd, shift, alt) && ImGui::IsKeyPressed(b.key, repeat);
   }
   // Just the key, modifiers left to the caller (a handler whose modifier rule is part of its own gating).
   inline bool KeyPressed(Act a, bool repeat = false) 
   {
      if (AgentPress() != (int)Act::Count)
         return AgentPress() == (int)a;
      return ImGui::IsKeyPressed(Of(a).key, repeat);
   }

   // The keys behind Alt and Shift (left, right, and ImGui's own modifier key), for input code that has to hide a held
   // modifier from the app for a moment (the pen and trackpad scroll, app/ui/PointerEmulation.h).
   inline void ModifierKeys(int alt[3], int shift[3])
   {
      alt[0] = ImGuiKey_LeftAlt; alt[1] = ImGuiKey_RightAlt; alt[2] = ImGuiMod_Alt;
      shift[0] = ImGuiKey_LeftShift; shift[1] = ImGuiKey_RightShift; shift[2] = ImGuiMod_Shift;
   }

   // The chord as menu text: "⌘⇧L" on macOS, "Ctrl+Shift+L" elsewhere.
   inline const char* Text(Act a)
   {
      static char buf[(int)Act::Count][32];
      char* s = buf[(int)a];
      const Bind& b = Of(a);
      const char* key = ImGui::GetKeyName(b.key);
      const bool cmd = b.mod == Mod::Cmd || b.mod == Mod::CmdShift || b.mod == Mod::CmdAny || b.mod == Mod::Term ||
                       b.mod == Mod::CmdPlain || b.mod == Mod::ChordCmd || b.mod == Mod::CmdShiftPlain ||
                       b.mod == Mod::CmdAlt || b.mod == Mod::CmdShiftAlt;
      const bool shift = b.mod == Mod::Shift || b.mod == Mod::CmdShift || b.mod == Mod::ShiftPlain ||
                         b.mod == Mod::CmdShiftPlain || b.mod == Mod::CmdShiftAlt;
      const bool alt = b.mod == Mod::AltNoCmd || b.mod == Mod::CmdAlt || b.mod == Mod::CmdShiftAlt;
      const bool ctrl = b.mod == Mod::Ctrl;
#if defined(__APPLE__)
      std::snprintf(s, 32, "%s%s%s%s%s", ctrl ? "\xE2\x8C\x83" : "", alt ? "\xE2\x8C\xA5" : "", cmd ? "\xE2\x8C\x98" : "",
                    shift ? "\xE2\x87\xA7" : "", key);
#else
      std::snprintf(s, 32, "%s%s%s%s", (cmd || ctrl) ? "Ctrl+" : "", alt ? "Alt+" : "", shift ? "Shift+" : "", key);
#endif
      return s;
   }

   // Focus helpers: the keys that move focus or close something, outside the table (owner 2026-11-24): modal
   // Esc / Enter, list arrows, Tab between fields. One place, so every dialog and list reads them the same way.
   // repeat defaults to ImGui's own default (true), as the call sites relied on.
   inline bool Cancel(bool repeat = true) { return ImGui::IsKeyPressed(ImGuiKey_Escape, repeat); }
   inline bool Enter(bool repeat = true) { return ImGui::IsKeyPressed(ImGuiKey_Enter, repeat); }
   // Enter on either keyboard (main or keypad).
   inline bool Confirm(bool repeat = true) { return Enter(repeat) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, repeat); }
   inline bool Up(bool repeat = true) { return ImGui::IsKeyPressed(ImGuiKey_UpArrow, repeat); }
   inline bool Down(bool repeat = true) { return ImGui::IsKeyPressed(ImGuiKey_DownArrow, repeat); }
   inline bool Left(bool repeat = true) { return ImGui::IsKeyPressed(ImGuiKey_LeftArrow, repeat); }
   inline bool Right(bool repeat = true) { return ImGui::IsKeyPressed(ImGuiKey_RightArrow, repeat); }
   // Tab to the next field, with the caller's key owner (so a panel can claim Tab from ImGui's own navigation).
   inline bool NextField(ImGuiInputFlags flags, ImGuiID owner) { return ImGui::IsKeyPressed(ImGuiKey_Tab, flags, owner); }
}
