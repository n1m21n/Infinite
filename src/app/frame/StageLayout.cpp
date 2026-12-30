// Split out of main(): see docs/plans/main-split/README.md (Block C)
#include "app/frame/FrameCtx.h"
#include "app/ui/CanvasMouse.h"
#include "app/ui/CanvasZoom.h"
#include "app/ui/design/Tokens.gen.h"
#include "app/ui/design/components/MenuParts.h"
#include "app/panels/CurveEditorPanel.h"
#include "app/panels/FieldPatcherPanel.h"
#include "app/ui/design/components/FormParts.h"
#include "app/ui/design/UiScope.h"
#include "app/ui/design/components/Surface.h"

namespace app
{
namespace
{
   bool CanvasZoomPointerInside(ImVec2 p)
   {
      return p.x >= gGraphScreenTL.x && p.y >= gGraphScreenTL.y && p.x <= gGraphScreenTL.x + gGraphScreenSize.x &&
             p.y <= gGraphScreenTL.y + gGraphScreenSize.y;
   }

   CanvasZoom::View CurrentCanvasView()
   {
      const ImVec2 sc = ed::GetViewScroll();
      CanvasZoom::View v;
      v.scrollX = sc.x;
      v.scrollY = sc.y;
      v.zoom = ed::GetViewZoom();
      return v;
   }

   void SetCanvasView(const CanvasZoom::View& v)
   {
      ed::SetViewZoom(v.zoom);
      ed::SetViewScroll(ImVec2(v.scrollX, v.scrollY));
   }

   // + / - (queued by StageLinks as gKbZoomSteps) and Ctrl + middle drag, applied before ed::Begin like the
   // WASD pan. Both zoom about the pointer, so the spot under it stays put. The wheel keeps the editor's own zoom.
   void ApplyCanvasZoomGestures(bool canvasHovered, bool zoomDragging)
   {
      static bool sDragging = false;
      static ImVec2 sDragStart;
      static CanvasZoom::View sDragView;
      const ImVec2 mouse = ImGui::GetMousePos();
      if (zoomDragging)
      {
         if (!sDragging)
         {
            sDragging = true;
            sDragStart = mouse;
            sDragView = CurrentCanvasView();
         }
         SetCanvasView(CanvasZoom::Drag(sDragView, sDragStart.x - gGraphScreenTL.x, sDragStart.y - gGraphScreenTL.y,
                                        mouse.x - sDragStart.x, mouse.y - sDragStart.y, tok::canvas_zoom_drag_per_px,
                                        tok::canvas_zoom_min, tok::canvas_zoom_max));
         gKbZoomed = false; // the saved Shift+Enter view no longer matches what is on screen
      }
      else
         sDragging = false;

      // Keys zoom only with the pointer over the canvas, so a docked panel's own + / - never zooms it too.
      if (gKbZoomSteps != 0 && canvasHovered && !sDragging)
         SetCanvasView(CanvasZoom::Step(CurrentCanvasView(), mouse.x - gGraphScreenTL.x, mouse.y - gGraphScreenTL.y,
                                        gKbZoomSteps, tok::canvas_zoom_key_step, tok::canvas_zoom_min,
                                        tok::canvas_zoom_max));
      gKbZoomSteps = 0;
   }
}

void DrawLayout(FrameCtx& fc)
{
   auto& frameId = fc.frameId;
   auto& savedWheel = fc.savedWheel;
   auto& savedWheelH = fc.savedWheelH;
   auto& kNodePanelWidth = fc.kNodePanelWidth;
   auto& viewportBottom = fc.viewportBottom;
   auto& viewportRight = fc.viewportRight;
   auto& matrixBottom = fc.matrixBottom;
   auto& matrixRight = fc.matrixRight;
   auto& perfBottom = fc.perfBottom;
   auto& perfRight = fc.perfRight;
   auto& arrangeBottom = fc.arrangeBottom;
   auto& sessionBottom = fc.sessionBottom;
   auto& arrangeRight = fc.arrangeRight;
   auto& graphHeight = fc.graphHeight;
   auto& dropInsideArrangePanel = fc.dropInsideArrangePanel;


      // The canvas zoomed wildly on a trackpad because it consumes raw wheel
      // deltas; damp them for the duration of the editor, then restore.
      ImGuiIO& io = ImGui::GetIO();
      savedWheel = io.MouseWheel;
      savedWheelH = io.MouseWheelH;
      io.MouseWheel *= gZoomSensitivity;
      io.MouseWheelH *= gZoomSensitivity;

      // Re-derive the node-editor canvas style (Bg/Grid/NodeBg/NodeBorder)
      // from the live theme every frame, the same reason glClearColor below
      // reads CurrentUiTheme() every frame instead of once: a preset switch
      // only reaches ed::Style through this call, and if that one call is
      // ever missed or lands before gEditor exists, the canvas is left
      // showing imgui-node-editor's own hardcoded constructor default -
      // Bg (60,60,70,200) - a flat, theme-independent grey that doesn't
      // match either preset. Cheap (a handful of style-table writes, no
      // allocation), so there is no reason to gate it behind the rare
      // preset-change event instead of just always being correct.
      ApplyTheme();
      ed::SetCurrentEditor(gEditor);

      // Dragging empty canvas should pan on a trackpad (Mac) or box-select with a mouse, but dragging a node should
      // move it. NavigateAction claims any drag on its configured button regardless of
      // what is underneath, so flip the button per-gesture using last frame's
      // hover state. On Mac, Shift+drag still gives a rubber-band selection.
      //
      // Any floating top-level window (Settings, a Field editor dialog,
      // Offline Render, the shortcuts/help windows, ...) drawn on top of the
      // canvas is a separate concern from the above: the node-editor's own
      // background hit-test in BuildControl (imgui_node_editor.cpp) uses
      // ImGuiHoveredFlags_RectOnly, which ignores window overlap entirely,
      // so a click on a floating window's title bar still reads as
      // "background click" to the canvas. Rather than lean on ImGui's own
      // (order-sensitive) window-hover resolution, test the mouse directly
      // against each such window's own last-known rect via FindWindowByName
      // - same-frame-accurate and independent of Begin() call order, so it
      // works even on the very next click right after a canvas pan.
      bool overFieldEditorWindow = false;
      bool canvasHovered = false;   // the pointer is over the canvas, with nothing floating on top
      bool zoomDragging = false;    // a Ctrl + middle drag is zooming the canvas
      {
         static const char* kFloatingWindowNames[] = {
            "Field element editor", "Field primitive editor", "Field pixel editor",
            "Field effect editor", "Field synth editor", "Field graph editor",
            "Settings", "All Shortcuts", "Infinite - help & module reference",
            "Offline Render"
         };
         const ImVec2 mp = ImGui::GetMousePos();
         for (const char* wname : kFloatingWindowNames)
         {
            ImGuiWindow* w = ImGui::FindWindowByName(I18n::L(wname));
            if (w != nullptr && w->WasActive)
            {
               ImRect r(w->Pos, w->Pos + w->Size);
               if (r.Contains(mp)) { overFieldEditorWindow = true; break; }
            }
         }
      }

      {
         ed::Config& liveCfg = const_cast<ed::Config&>(ed::GetConfig(gEditor));
         // Mac keeps left-drag-pans; on a mouse (Windows, Linux) left drag on empty canvas is a selection box and
         // the middle button pans (right drag pans too). See ui/CanvasMouse.h.
         CanvasMouse::Input in;
         in.leftPressedOnEmpty = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !gHoveringItem &&
                                 !overFieldEditorWindow && !io.KeyShift;
         in.leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
         in.middlePressedOnCanvas = ImGui::IsMouseClicked(ImGuiMouseButton_Middle) && !overFieldEditorWindow;
         in.middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
         // Ctrl + middle drag zooms instead of panning, only when it starts over the canvas itself (last frame's
         // rect; it only moves when a panel opens or the window resizes).
         canvasHovered = !overFieldEditorWindow && ImGui::IsWindowHovered() &&
                         CanvasZoomPointerInside(ImGui::GetMousePos());
         in.ctrlHeld = io.KeyCtrl && canvasHovered;
         static CanvasMouse::State sPan;
         liveCfg.NavigateButtonIndex = CanvasMouse::NavigateButton(sPan, in, CanvasMouse::kLeftDragPans);
         gPanWithLeft = sPan.panLeft;
         zoomDragging = sPan.zoomMiddle;
      }

      kNodePanelWidth = tok::stage_layout_node_panel_width;
      PersistPanelLayoutIfChanged();
      const bool viewportPanelOpen = gViewportPanelOpen;
      viewportBottom = viewportPanelOpen && gViewportPanelDock == 0;
      viewportRight = viewportPanelOpen && gViewportPanelDock == 1;
      const bool viewportLeft = viewportPanelOpen && gViewportPanelDock == 2;
      const bool viewportTop = viewportPanelOpen && gViewportPanelDock == 3;
      matrixBottom = gModMatrixOpen && gModMatrixDock == 0;
      matrixRight = gModMatrixOpen && gModMatrixDock == 1;
      const bool matrixLeft = gModMatrixOpen && gModMatrixDock == 2;
      const bool matrixTop = gModMatrixOpen && gModMatrixDock == 3;
      perfBottom = gPerfPanelOpen && gPerfPanelDock == 0;
      perfRight = gPerfPanelOpen && gPerfPanelDock == 1;
      const bool perfLeft = gPerfPanelOpen && gPerfPanelDock == 2;
      const bool perfTop = gPerfPanelOpen && gPerfPanelDock == 3;
      arrangeBottom = gArrangePanelOpen && ArrangePanelDock() == 0;
      arrangeRight = gArrangePanelOpen && ArrangePanelDock() == 1;
      const bool arrangeLeft = gArrangePanelOpen && ArrangePanelDock() == 2;
      const bool arrangeTop = gArrangePanelOpen && ArrangePanelDock() == 3;
      // The Session panel docks on the Timeline's side (bottom or top).
      sessionBottom = gSessionPanelOpen && ArrangePanelDock() == 0;
      const bool sessionTop = gSessionPanelOpen && ArrangePanelDock() == 3;

      // Maintain keyboard focus states across docked panels and canvas regardless of dock order
      if ((ImGui::IsMouseClicked(ImGuiMouseButton_Left) || MenuParts::RightPressed()) &&
          !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
      {
         const ImVec2 m = ImGui::GetIO().MousePos;
         const bool inArrange = gArrangePanelOpen &&
            (m.x >= gArrangePanelRectMin.x && m.x <= gArrangePanelRectMax.x &&
             m.y >= gArrangePanelRectMin.y && m.y <= gArrangePanelRectMax.y);
         const bool inPerf = gPerfPanelOpen &&
            (m.x >= gPerfPanelRectMin.x && m.x <= gPerfPanelRectMax.x &&
             m.y >= gPerfPanelRectMin.y && m.y <= gPerfPanelRectMax.y);

         const bool inSession = gSessionPanelOpen &&
            (m.x >= gSessionPanelRectMin.x && m.x <= gSessionPanelRectMax.x &&
             m.y >= gSessionPanelRectMin.y && m.y <= gSessionPanelRectMax.y);

         gArrangeClaimedKeys = inArrange;
         gSessionClaimedKeys = inSession;
         gArrangeFocused = inArrange || inSession || (gSampleStudioOpen && gSampleStudioClaimedKeys) ||
                           (gPianoRollOpen && gPianoRollClaimedKeys) || (gView3DOpen && (gView3DClaimedKeys || gView3DDock == 4)) || (gView2DOpen && (gView2DClaimedKeys || gView2DDock == 4)) || (gMixerPanelOpen && gMixerClaimedKeys) ||
                           (gCurveEditorOpen && gCurveEditorClaimedKeys) || (gDrumPanelOpen && gDrumClaimedKeys) ||
                           (gFieldPatcherOpen && gFieldPatcherClaimedKeys);

         gPerfMatrixClaimedKeys = inPerf;
         gPerfMatrixFocused = inPerf && gPerfEditMode;
      }
      else
      {
         if (!gArrangePanelOpen)
            gArrangeClaimedKeys = false;
         if (!gSessionPanelOpen)
            gSessionClaimedKeys = false;
         gArrangeFocused = gArrangeClaimedKeys || gSessionClaimedKeys || (gSampleStudioOpen && gSampleStudioClaimedKeys) ||
                        (gPianoRollOpen && gPianoRollClaimedKeys) || (gView3DOpen && (gView3DClaimedKeys || gView3DDock == 4)) || (gView2DOpen && (gView2DClaimedKeys || gView2DDock == 4)) || (gMixerPanelOpen && gMixerClaimedKeys) ||
                           (gCurveEditorOpen && gCurveEditorClaimedKeys) || (gDrumPanelOpen && gDrumClaimedKeys) ||
                           (gFieldPatcherOpen && gFieldPatcherClaimedKeys);

         if (!gPerfPanelOpen)
         {
            gPerfMatrixClaimedKeys = false;
            gPerfMatrixFocused = false;
         }
         else
         {
            gPerfMatrixFocused = gPerfMatrixClaimedKeys && gPerfEditMode;
         }
      }

      // Drop the 3D render state of any node no longer in the panel. Done
      // here, at the top of the next frame, rather than at the moment its
      // card was closed: that card had already submitted its texture to that
      // frame's draw list, and destroying the FBO first would leave the draw
      // list blitting a deleted texture.
      for (auto it = gPanelViewports.begin(); it != gPanelViewports.end(); )
      {
         const bool stillShown = gViewportPanelOpen && (std::find(gViewportPanelNodes.begin(), gViewportPanelNodes.end(),
                                           it->first) != gViewportPanelNodes.end());
         it = stillShown ? std::next(it) : gPanelViewports.erase(it);
      }

      // Clamp the (drag-resizable) panel against the window before anything
      // reserves space from it, so dragging the grip can never squeeze the
      // canvas out of existence or push a panel off the far edge. Runs every
      // frame regardless of whether a drag is in progress - previously the
      // floor (kViewportPanelMin*) was only re-applied inside the grip's own
      // active-drag branch, so this upper-bound-only clamp could hold the
      // panel below its minimum indefinitely once something pushed it there.
      {
         const ImVec2 room = Ui::Avail();
         // The panels compete for the same room, so each panel's clamp
         // subtracts the other panels' current footprint when they'd otherwise
         // share a row/column - a same-side or same-row pair (e.g. both
         // right-docked) still fits because the draw order below chains
         // them with SameLine rather than overlapping.
         const bool matrixHorizontal = gModMatrixOpen && (gModMatrixDock == 1 || gModMatrixDock == 2);
         const bool matrixVertical = gModMatrixOpen && (gModMatrixDock == 0 || gModMatrixDock == 3);
         const bool perfHorizontal = gPerfPanelOpen && (gPerfPanelDock == 1 || gPerfPanelDock == 2);
         const bool perfVertical = gPerfPanelOpen && (gPerfPanelDock == 0 || gPerfPanelDock == 3);
         const bool viewportHorizontal = viewportPanelOpen && (gViewportPanelDock == 1 || gViewportPanelDock == 2);
         const bool viewportVertical = viewportPanelOpen && (gViewportPanelDock == 0 || gViewportPanelDock == 3);
         const bool arrangeHorizontal = gArrangePanelOpen && (ArrangePanelDock() == 1 || ArrangePanelDock() == 2);
         const bool arrangeVertical = gArrangePanelOpen && (ArrangePanelDock() == 0 || ArrangePanelDock() == 3);

         const float maxHeight = std::max(kViewportPanelMinHeight,
                                          room.y - tok::dock_canvas_min_h - (matrixVertical ? gModMatrixHeight : 0.0f)
                                                          - (perfVertical ? gPerfPanelHeight : 0.0f)
                                                          - (arrangeVertical ? gArrangePanelHeight : 0.0f) - ((sessionTop || sessionBottom) ? gSessionPanelHeight : 0.0f));
         const float maxWidth = std::max(kViewportPanelMinWidth,
                                         room.x - tok::dock_canvas_min_w - (gNodePanelOpen ? kNodePanelWidth : 0.0f) -
                                         (matrixHorizontal ? gModMatrixWidth : 0.0f) -
                                         (perfHorizontal ? gPerfPanelWidth : 0.0f) -
                                         (arrangeHorizontal ? gArrangePanelWidth : 0.0f));
         gViewportPanelHeight = std::min(std::max(gViewportPanelHeight, kViewportPanelMinHeight), maxHeight);
         gViewportPanelWidth = std::min(std::max(gViewportPanelWidth, kViewportPanelMinWidth), maxWidth);

         const float maxMatrixHeight = std::max(kModMatrixMinHeight,
                                                room.y - tok::dock_canvas_min_h - (viewportVertical ? gViewportPanelHeight : 0.0f)
                                                                - (perfVertical ? gPerfPanelHeight : 0.0f)
                                                                - (arrangeVertical ? gArrangePanelHeight : 0.0f) - ((sessionTop || sessionBottom) ? gSessionPanelHeight : 0.0f));
         const float maxMatrixWidth = std::max(kModMatrixMinWidth,
                                               room.x - tok::dock_canvas_min_w - (gNodePanelOpen ? kNodePanelWidth : 0.0f) -
                                               (viewportHorizontal ? gViewportPanelWidth : 0.0f) -
                                               (perfHorizontal ? gPerfPanelWidth : 0.0f) -
                                               (arrangeHorizontal ? gArrangePanelWidth : 0.0f));
         gModMatrixHeight = std::min(std::max(gModMatrixHeight, kModMatrixMinHeight), maxMatrixHeight);
         gModMatrixWidth = std::min(std::max(gModMatrixWidth, kModMatrixMinWidth), maxMatrixWidth);

         const float maxPerfHeight = std::max(kPerfPanelMinHeight,
                                              room.y - tok::dock_canvas_min_h - (viewportVertical ? gViewportPanelHeight : 0.0f)
                                                              - (matrixVertical ? gModMatrixHeight : 0.0f)
                                                              - (arrangeVertical ? gArrangePanelHeight : 0.0f) - ((sessionTop || sessionBottom) ? gSessionPanelHeight : 0.0f));
         const float maxPerfWidth = std::max(kPerfPanelMinWidth,
                                             room.x - tok::dock_canvas_min_w - (gNodePanelOpen ? kNodePanelWidth : 0.0f) -
                                             (viewportHorizontal ? gViewportPanelWidth : 0.0f) -
                                             (matrixHorizontal ? gModMatrixWidth : 0.0f) -
                                             (arrangeHorizontal ? gArrangePanelWidth : 0.0f));
         gPerfPanelHeight = std::min(std::max(gPerfPanelHeight, kPerfPanelMinHeight), maxPerfHeight);
         gPerfPanelWidth = std::min(std::max(gPerfPanelWidth, kPerfPanelMinWidth), maxPerfWidth);

         const float maxArrangeHeight = std::max(kArrangePanelMinHeight,
                                                 room.y - tok::dock_canvas_min_h - (viewportVertical ? gViewportPanelHeight : 0.0f)
                                                                 - (matrixVertical ? gModMatrixHeight : 0.0f)
                                                                 - (perfVertical ? gPerfPanelHeight : 0.0f)
                                                                 - ((sessionTop || sessionBottom) ? gSessionPanelHeight : 0.0f));
         const float maxArrangeWidth = std::max(kArrangePanelMinWidth,
                                                room.x - tok::dock_canvas_min_w - (gNodePanelOpen ? kNodePanelWidth : 0.0f) -
                                                (viewportHorizontal ? gViewportPanelWidth : 0.0f) -
                                                (matrixHorizontal ? gModMatrixWidth : 0.0f) -
                                                (perfHorizontal ? gPerfPanelWidth : 0.0f));
         gArrangePanelHeight = std::min(std::max(gArrangePanelHeight, kArrangePanelMinHeight), maxArrangeHeight);
         gArrangePanelWidth = std::min(std::max(gArrangePanelWidth, kArrangePanelMinWidth), maxArrangeWidth);
         const float maxSessionHeight = std::max(kSessionPanelMinHeight,
                                                 room.y - tok::dock_canvas_min_h - (viewportVertical ? gViewportPanelHeight : 0.0f)
                                                                 - (matrixVertical ? gModMatrixHeight : 0.0f)
                                                                 - (perfVertical ? gPerfPanelHeight : 0.0f)
                                                                 - (arrangeVertical ? gArrangePanelHeight : 0.0f));
         gSessionPanelHeight = std::min(std::max(gSessionPanelHeight, kSessionPanelMinHeight), maxSessionHeight);
      }

      // Measured before the top/left panels below consume any of it, so the
      // canvas gets what is left after every reservation rather than after
      // only the ones that happen to draw first.
      //
      // A top/bottom-docked panel is its own row, separate from the canvas
      // row below/above it - unlike right/left, which share the canvas's row
      // via SameLine() - so it costs one extra ItemSpacing.y that a same-line
      // dock never does. That gap is easy to forget in this budget; forgetting
      // it is exactly what grows the outer window's own scrollbar (see the
      // NoScrollbar comment on its Begin() call above).
      // Each top/bottom-docked panel is its own row, so each costs one extra
      // ItemSpacing.y that a SameLine'd left/right dock never does.
      // Undercounting this is exactly what grows the shell window's own
      // scrollbar.
      float topBottom = 0.0f;
      int   topBottomRows = 0;
      if (viewportTop || viewportBottom) { topBottom += gViewportPanelHeight; topBottomRows++; }
      if (matrixTop   || matrixBottom)   { topBottom += gModMatrixHeight;     topBottomRows++; }
      if (perfTop     || perfBottom)     { topBottom += gPerfPanelHeight;     topBottomRows++; }
      // The Mixer panel docks at the bottom or the top; its size is kept inside the window here.
      gMixerPanelDock = gMixerPanelDock == 3 ? 3 : 0; // bottom or top only
      const bool mixerRow = gMixerPanelOpen && (gMixerPanelDock == 0 || gMixerPanelDock == 3);
      if (mixerRow)
      {
         gMixerPanelHeight = std::clamp(gMixerPanelHeight, kMixerPanelMinHeight,
                                        std::max(kMixerPanelMinHeight, Ui::AvailH() - topBottom - tok::dock_canvas_min_h));
         topBottom += gMixerPanelHeight;
         topBottomRows++;
      }
      gMixerPanelWidth = std::clamp(gMixerPanelWidth, kMixerPanelMinWidth,
                                    std::max(kMixerPanelMinWidth, Ui::AvailW() - tok::dock_canvas_keep_w));
      if (arrangeTop  || arrangeBottom)  { topBottom += gArrangePanelHeight;  topBottomRows++; }
      if (sessionTop  || sessionBottom)  { topBottom += gSessionPanelHeight;  topBottomRows++; }
      if (gSampleStudioOpen)
      {
         gSampleStudioHeight = std::clamp(gSampleStudioHeight, tok::dock_sample_studio_min_h, std::max(tok::dock_sample_studio_min_h, Ui::AvailH() - topBottom - tok::dock_canvas_min_h));
         topBottom += gSampleStudioHeight;
         topBottomRows++;
      }
      else
         SampleStudioWhenClosed();
      // The 2D and 3D Views dock on any side, or Fill (4): the view takes the canvas's place.
      gView3DDock = std::clamp(gView3DDock, 0, 4);
      gView2DDock = std::clamp(gView2DDock, 0, 4);
      if (gView3DOpen && gView2DOpen && gView3DDock == 4 && gView2DDock == 4)
         gView3DDock = gView3DDockBack == 4 ? 0 : gView3DDockBack; // one view fills at a time
      const bool view3DRow = gView3DOpen && (gView3DDock == 0 || gView3DDock == 3);
      const bool view2DRow = gView2DOpen && (gView2DDock == 0 || gView2DDock == 3);
      const bool view3DFill = gView3DOpen && gView3DDock == 4;
      const bool view2DFill = gView2DOpen && gView2DDock == 4;
      if (view3DRow)
      {
         gView3DHeight = std::clamp(gView3DHeight, tok::dock_view_min_h, std::max(tok::dock_view_min_h, Ui::AvailH() * tok::dock_view_max_frac));
         topBottom += gView3DHeight;
      }
      if (view2DRow)
      {
         gView2DHeight = std::clamp(gView2DHeight, tok::dock_view_min_h, std::max(tok::dock_view_min_h, Ui::AvailH() * tok::dock_view_max_frac));
         topBottom += gView2DHeight;
      }
      {
         const float widest = std::max(tok::dock_view_min_w, Ui::AvailW() - tok::dock_canvas_keep_w);
         gView3DWidth = std::clamp(gView3DWidth, tok::dock_view_min_w, widest);
         gView2DWidth = std::clamp(gView2DWidth, tok::dock_view_min_w, widest);
      }
      if (gPianoRollOpen)
      {
         gPianoRollHeight = std::clamp(gPianoRollHeight, tok::dock_piano_roll_min_h, std::max(tok::dock_piano_roll_min_h, Ui::AvailH() - topBottom - tok::dock_canvas_min_h));
         topBottom += gPianoRollHeight;
         topBottomRows++;
      }
      if (gDrumPanelDock != 3)
         gDrumPanelDock = 0; // bottom or top only
      if (gDrumPanelOpen)
      {
         // User-sized by the grip; a short window trims it.
         gDrumPanelHeight = std::clamp(gDrumPanelHeight, tok::dock_drum_min_h, std::max(tok::dock_drum_min_h, Ui::AvailH() - topBottom - tok::dock_canvas_min_h));
         topBottom += gDrumPanelHeight;
         topBottomRows++;
      }
      if (gCurveEditorDock != 3)
         gCurveEditorDock = 0; // bottom or top only
      if (gCurveEditorOpen)
      {
         gCurveEditorHeight = std::clamp(gCurveEditorHeight, tok::dock_curve_min_h, std::max(tok::dock_curve_min_h, Ui::AvailH() - topBottom - tok::dock_canvas_min_h));
         topBottom += gCurveEditorHeight;
         topBottomRows++;
      }
      if (gFieldPatcherDock != 3)
         gFieldPatcherDock = 0; // bottom or top only
      if (gFieldPatcherOpen)
      {
         const float room = std::max(tok::dock_field_min_h, Ui::AvailH() - topBottom - tok::dock_canvas_min_h);
         gFieldPatcherHeight = std::clamp(gFieldPatcherHeight, tok::dock_field_min_h, room);
         // Maximised, the patcher takes the canvas row (the view-fill path below), so it reserves no row of its own.
         // It used to reserve the window less a margin while the canvas kept its 150 px minimum: a canvas strip sat
         // above the patcher and the patcher's bottom ran off the window. A filling 2D/3D view wins the row.
         if (view3DFill || view2DFill)
            gFieldPatcherMaximised = false;
         if (!gFieldPatcherMaximised)
         {
            gFieldPatcherShownHeight = gFieldPatcherHeight;
            topBottom += gFieldPatcherShownHeight;
            topBottomRows++;
         }
      }
      else
         gFieldPatcherMaximised = false;
      if (TerminalDocked() && (gTerminalDock == 0 || gTerminalDock == 3))
      {
         gTerminalHeight = std::clamp(gTerminalHeight, tok::dock_terminal_min_h, std::max(tok::dock_terminal_min_h, Ui::AvailH() - topBottom - tok::dock_canvas_min_h));
         topBottom += gTerminalHeight;
         topBottomRows++;
      }
      // No ItemSpacing term: every docked panel is laid out flush (its
      // Draw*Docked zeroes the spacing around its own outer child, and the
      // SameLine chaining below passes an explicit 0 gap), so reserving a
      // row gap here would leave an unused windowBg strip at the bottom -
      // which is the same visible bar, just moved.
      (void)topBottomRows;
      graphHeight = std::max(tok::dock_canvas_min_h,
         Ui::AvailH() - topBottom);

      // Top- and left-docked panels draw before the canvas: nothing else in
      // this window reserves space above or left of it, so each has to
      // consume its own room here, before the canvas cursor position (and
      // gGraphScreenTL below) reflect it.
      if (viewportTop)
         DrawViewportPanelDocked("##viewportpanel_top", ImVec2(0, gViewportPanelHeight));
      if (matrixTop)
         DrawModMatrixDocked("##modmatrix_top", ImVec2(0, gModMatrixHeight));
      if (perfTop)
         DrawPerfPanelDocked("##perfpanel_top", ImVec2(0, gPerfPanelHeight));
      if (gMixerPanelOpen && gMixerPanelDock == 3)
         DrawMixerPanelDocked("##mixerpanel_top", ImVec2(0, gMixerPanelHeight));
      if (arrangeTop)
         DrawArrangePanelDocked("##arrangepanel_top", ImVec2(0, gArrangePanelHeight));
      if (sessionTop)
         DrawSessionPanelDocked("##sessionpanel_top", ImVec2(0, gSessionPanelHeight));
      if (gSampleStudioOpen && gSampleStudioDock == 3)
         DrawSampleStudioDocked("##samplestudio_top", ImVec2(0, gSampleStudioHeight));
      if (gPianoRollOpen && gPianoRollDock == 3)
         DrawPianoRollDocked("##pianoroll_top", ImVec2(0, gPianoRollHeight));
      if (gDrumPanelOpen && gDrumPanelDock == 3)
         DrawDrumPanelDocked("##drums_top", ImVec2(0, gDrumPanelHeight));
      if (gView3DOpen && gView3DDock == 3)
         DrawView3DDocked("##view3d_top", ImVec2(0, gView3DHeight));
      if (gView2DOpen && gView2DDock == 3)
         DrawView2DDocked("##view2d_top", ImVec2(0, gView2DHeight));
      if (gCurveEditorOpen && gCurveEditorDock == 3)
         DrawCurveEditorDocked("##curveeditor_top", ImVec2(0, gCurveEditorHeight));
      if (gFieldPatcherOpen && gFieldPatcherDock == 3 && !gFieldPatcherMaximised)
         DrawFieldPatcherDocked("##fieldpatcher_top", ImVec2(0, gFieldPatcherShownHeight));
      if (TerminalDocked() && gTerminalDock == 3)
         DrawTerminalDocked("##terminal_top", ImVec2(0, gTerminalHeight));
      // Fill: the view (or fullscreen Chat/Band) gets the canvas's row. The canvas row is then laid out below the window
      // (clipped, no pointer), so the graph keeps cooking; the bottom rows resume right under it (StageSidePanels).
      const bool fieldFill = gFieldPatcherOpen && gFieldPatcherMaximised;
      const bool terminalFill = gTerminalOpen && !gTerminalFloating && gTerminalFill;
      fc.viewFill = view3DFill || view2DFill || fieldFill || terminalFill;
      if (fc.viewFill)
      {
         if (terminalFill)
            DrawTerminalDocked("##terminal_fill", ImVec2(0, graphHeight));
         else if (view3DFill)
            DrawView3DDocked("##view3d_fill", ImVec2(0, graphHeight));
         else if (view2DFill)
            DrawView2DDocked("##view2d_fill", ImVec2(0, graphHeight));
         else
         {
            gFieldPatcherShownHeight = graphHeight;
            DrawFieldPatcherDocked("##fieldpatcher_fill", ImVec2(0, graphHeight));
         }
         {
            // Full means full: the margins around the filling view are painted solid, so nothing behind (the
            // canvas's cables, the stage backdrop) shows through. The parent's draw list sits under the view's child.
            ImGuiWindow* w = ImGui::GetCurrentWindow();
            // The whole shell below the bar is painted, not a band round the view: the gaps between the view and the
            // rows docked under it showed the graph canvas through. Docked rows are child windows and draw on top.
            ImDrawList* bl = w->DrawList;
            bl->PushClipRect(w->Rect().Min, w->Rect().Max, false);
            Surface::Bar(bl, ImVec2(w->Pos.x, w->InnerRect.Min.y), w->Rect().Max, ImGui::GetColorU32(ImGuiCol_WindowBg));
            bl->PopClipRect();
         }
         fc.viewFillResume = ImGui::GetCursorPos();
         fc.viewFillMax = ImGui::GetCurrentWindow()->DC.CursorMaxPos;
         ImGui::SetCursorPosY(fc.viewFillResume.y + ImGui::GetIO().DisplaySize.y + tok::stage_layout_span); // ui-layout: canvas (the view-fill row steps around the off-window canvas)
      }
      if (viewportLeft)
      {
         DrawViewportPanelDocked("##viewportpanel_left", ImVec2(gViewportPanelWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }
      if (matrixLeft)
      {
         DrawModMatrixDocked("##modmatrix_left", ImVec2(gModMatrixWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }
      if (gMixerPanelOpen && gMixerPanelDock == 2)
      {
         DrawMixerPanelDocked("##mixerpanel_left", ImVec2(gMixerPanelWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }
      if (perfLeft)
      {
         DrawPerfPanelDocked("##perfpanel_left", ImVec2(gPerfPanelWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }
      if (arrangeLeft)
      {
         DrawArrangePanelDocked("##arrangepanel_left", ImVec2(gArrangePanelWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }
      if (TerminalDocked() && (gTerminalDock == 1 || gTerminalDock == 2))
         gTerminalWidth = std::clamp(gTerminalWidth, tok::dock_terminal_min_w, std::max(tok::dock_terminal_min_w, Ui::AvailW() - tok::dock_canvas_keep_w));
      if (TerminalDocked() && gTerminalDock == 2)
      {
         DrawTerminalDocked("##terminal_left", ImVec2(gTerminalWidth, graphHeight));
         FormParts::Inline(0.0f, 0.0f);
      }
      if (gView3DOpen && gView3DDock == 2)
      {
         DrawView3DDocked("##view3d_left", ImVec2(gView3DWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }
      if (gView2DOpen && gView2DDock == 2)
      {
         DrawView2DDocked("##view2d_left", ImVec2(gView2DWidth, graphHeight));
         Ui::SameRow(Ui::Space::None);
      }

      // Cleared here rather than at the top of the frame: a top/left-docked
      // matrix panel draws before the graph below (see the comment above),
      // so it just read *last* frame's FrameParams above - clearing only
      // now, after that read and before the graph repopulates it, is what
      // lets that panel show a real (one-frame-stale) Value instead of "--"
      // every frame. A right/bottom-docked matrix draws after the graph and
      // is unaffected either way, since by then this frame's params are in.
      // B4 fixture: bind the LFO to the camera's "orbit" slider by name, from
      // last frame's registrations, just before they are cleared. Bind()
      // takes the UI's param index, which is draw order, not VisitParams order.
      if (frameId == 4 && sBenchB4LfoIdx >= 0)
      {
         bool bound = false;
         for (const ParamRef& ref : Modulation::Instance().FrameParams())
         {
            if (ref.nodeIndex == sBenchB4CamIdx && ref.name == "orbit")
            {
               Modulation::Instance().Bind(sBenchB4CamIdx, ref.paramIndex, sBenchB4LfoIdx, 0);
               bound = true;
               break;
            }
         }
         if (!bound)
            fprintf(stderr, "B4: camera orbit param not registered, camera will not move\n");
      }
      Modulation::Instance().ClearFrameParams();
      // The grab set is per frame too: a stale entry would freeze a param forever.
      gPredictorGrabsPrev.swap(gPredictorGrabs);
      gPredictorGrabs.clear();

      // One combined reservation for every right-docked panel, computed
      // together so ImGui's SameLine() chaining after ed::End() lays them out
      // side by side instead of one clipping the other or the two overlapping.
      float rightReserved = 0.0f;
      if (gNodePanelOpen) rightReserved += kNodePanelWidth;
      if (viewportRight) rightReserved += gViewportPanelWidth;
      if (matrixRight) rightReserved += gModMatrixWidth;
      if (perfRight) rightReserved += gPerfPanelWidth;
      if (gMixerPanelOpen && gMixerPanelDock == 1) rightReserved += gMixerPanelWidth;
      if (arrangeRight) rightReserved += gArrangePanelWidth;
      if (TerminalDocked() && gTerminalDock == 1) rightReserved += gTerminalWidth;
      if (gView3DOpen && gView3DDock == 1) rightReserved += gView3DWidth;
      if (gView2DOpen && gView2DDock == 1) rightReserved += gView2DWidth;
      if (gHistoryOpen)
      {
         gHistoryWidth = std::min(gHistoryWidth, std::max(tok::dock_history_min_w, Ui::AvailW() * tok::dock_history_max_frac));
         rightReserved += gHistoryWidth;
      }
      const float graphWidth = rightReserved > 0.0f
                                  ? std::max(tok::dock_canvas_min_w, Ui::AvailW() - rightReserved)
                                  : 0.0f;

      // The canvas rect, captured here rather than from inside the editor:
      // ed::Begin does not open a child window (ImGuiEx::Canvas draws straight
      // into the current one), so GetWindowPos/GetWindowSize in there report
      // the whole app window - menu bar and docked module panel included.
      // Anything positioned against that, the minimap especially, would sit
      // outside the graph and over a panel - which is also why the left panel
      // above has to draw before this capture rather than after.
      gGraphScreenTL = ImGui::GetCursorScreenPos();
      gGraphScreenSize = ImVec2(graphWidth > 0.0f ? graphWidth : Ui::AvailW(),
                                graphHeight);

      ed::GetStyle().GridSpacing = gGridSnap;
      if (gKbViewRestore)
      {
         ed::SetViewZoom(gKbSavedZoom);
         ed::SetViewScroll(gKbSavedScroll);
         gKbViewRestore = false;
      }
      if (gKbPan.x != 0.0f || gKbPan.y != 0.0f)
      {
         const ImVec2 sc = ed::GetViewScroll();
         ed::SetViewScroll(ImVec2(sc.x + gKbPan.x, sc.y + gKbPan.y));
         gKbPan = ImVec2(0.0f, 0.0f);
      }
      ApplyCanvasZoomGestures(canvasHovered, zoomDragging);
      ed::Begin("graph", ImVec2(graphWidth, graphHeight));
      gParamPinScreenList.clear();
      // Shift-held movement is the sole trigger for gesture recording - see
      // GestureRecorder.h. Checked once per frame here (not per-widget) so
      // every param touched while Shift stays down joins the same session.
      // The clock itself only advances while Transport is playing, so
      // pausing (spacebar) freezes a looping recording in place instead of
      // letting it keep animating on wall-clock time - see AdvanceClock.
      GestureRecorder::Instance().AdvanceClock(ImGui::GetIO().DeltaTime, Transport::Instance().IsPlaying());
      GestureRecorder::Instance().BeginFrame(ImGui::GetIO().KeyShift, GesturePlaybackClock());
      gGlobalScaleTooltipHovered = false;
      gNodeHoverTip.clear();
      gNodeHelpTip.clear();

      if (!gPendingSelect.empty())
      {
         bool first = true;
         for (int nodeId : gPendingSelect)
         {
            ed::SelectNode(nodeId, !first);
            first = false;
         }
         gPendingSelect.clear();
      }

      // Where a panel-spawned node should land. ScreenToCanvas is only valid
      // inside the editor, so it is captured here and used after ed::End().
      gViewCenterCanvas = ed::ScreenToCanvas(
         ImVec2(gGraphScreenTL.x + gGraphScreenSize.x * 0.5f,
                gGraphScreenTL.y + gGraphScreenSize.y * 0.5f));

      // Dropping a file on the canvas spawns the matching source node, already
      // loaded, at the drop point. Skip entirely if the drop landed inside the
      // Arrange panel's own screen rect - that panel has its own row-level
      // drop handling (DrawArrangePanelContent) which is order-dependent on
      // dock side (it can run before OR after this block, depending on
      // Arrange::Settings::dockSide), so this canvas handler must not race it
      // for gDroppedFiles by consuming/clearing paths meant for the timeline.
      // The Session panel's cells take Finder drops the same way, so the canvas must not take those either.
      dropInsideArrangePanel = (gDropPos.x >= gArrangePanelRectMin.x && gDropPos.x < gArrangePanelRectMax.x &&
                                gDropPos.y >= gArrangePanelRectMin.y && gDropPos.y < gArrangePanelRectMax.y) ||
                               (gSessionPanelOpen && gDropPos.x >= gSessionPanelRectMin.x && gDropPos.x < gSessionPanelRectMax.x &&
                                gDropPos.y >= gSessionPanelRectMin.y && gDropPos.y < gSessionPanelRectMax.y) ||
                               (gSampleStudioOpen && gDropPos.x >= gSampleStudioRectMin.x && gDropPos.x < gSampleStudioRectMax.x &&
                                gDropPos.y >= gSampleStudioRectMin.y && gDropPos.y < gSampleStudioRectMax.y) ||
                               (gPianoRollOpen && gDropPos.x >= gPianoRollRectMin.x && gDropPos.x < gPianoRollRectMax.x &&
                                gDropPos.y >= gPianoRollRectMin.y && gDropPos.y < gPianoRollRectMax.y) ||
                               (gView3DOpen && gDropPos.x >= gView3DRectMin.x && gDropPos.x < gView3DRectMax.x &&
                                gDropPos.y >= gView3DRectMin.y && gDropPos.y < gView3DRectMax.y) ||
                               (gView2DOpen && gDropPos.x >= gView2DRectMin.x && gDropPos.x < gView2DRectMax.x &&
                                gDropPos.y >= gView2DRectMin.y && gDropPos.y < gView2DRectMax.y) ||
                               (gTerminalOpen && gDropPos.x >= gTerminalRectMin.x && gDropPos.x < gTerminalRectMax.x &&
                                gDropPos.y >= gTerminalRectMin.y && gDropPos.y < gTerminalRectMax.y);
      if (!gDroppedFiles.empty() && gSoundPatchOpen && SoundPatchTakeDrop(gDroppedFiles, gDropPos))
         gDroppedFiles.clear();
      // Files dropped on the Terminal become shell words at its prompt.
      if (!gDroppedFiles.empty() && gTerminalOpen && gDropPos.x >= gTerminalRectMin.x && gDropPos.x < gTerminalRectMax.x &&
          gDropPos.y >= gTerminalRectMin.y && gDropPos.y < gTerminalRectMax.y)
      {
         gTerminalDropPending = gDroppedFiles;
         gDroppedFiles.clear();
      }}
}
