// Minimap (moved verbatim from main.cpp).
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/ColourMath.h"
#include "app/ui/design/UiInteract.h"
#include "app/ui/design/components/PanelFrame.h"
#include "app/AppShared.h"

namespace app
{
   // Drawn inside the ed::Suspend() block alongside the popups, so plain
   // ImGui widgets work normally without the editor intercepting the mouse.
   // ui-content-begin: minimap: a scaled picture of the node canvas
   void DrawMinimap()
   {
      if (!gMinimapEnabled || gNodes.empty())
         return;

      const float pad = tok::space_3_5;
      const float w = gMinimapSize;
      const float h = gMinimapSize * tok::minimap_h_ratio;

      ImVec2 origin;
      switch (gMinimapCorner)
      {
         case 0: origin = ImVec2(gGraphScreenTL.x + pad, gGraphScreenTL.y + pad); break;
         case 1: origin = ImVec2(gGraphScreenTL.x + gGraphScreenSize.x - w - pad,
                                 gGraphScreenTL.y + pad); break;
         case 2: origin = ImVec2(gGraphScreenTL.x + pad,
                                 gGraphScreenTL.y + gGraphScreenSize.y - h - pad); break;
         default: origin = ImVec2(gGraphScreenTL.x + gGraphScreenSize.x - w - pad,
                                  gGraphScreenTL.y + gGraphScreenSize.y - h - pad); break;
      }

      // World-space bounds of every node, in an assumed node footprint - the
      // editor does not expose node sizes outside BeginNode/EndNode, and a
      // minimap dot does not need to be pixel-accurate to be useful.
      //
      // Deliberately NOT including the current viewport in this box: before
      // the view has ever been fit to content (or after zooming way out) the
      // viewport can span a world area far larger than where the nodes
      // actually are, which would crush every node down into one corner to
      // make room for a mostly-empty viewport rectangle. The map fits the
      // content; the viewport indicator below is clipped to the panel
      // instead, the same way a game minimap lets the camera frustum run off
      // the edge rather than rescaling the whole map to contain it.
      const float kNodeW = tok::minimap_node_w, kNodeH = tok::minimap_node_h;
      float minX = tok::minimap_min_x, minY = tok::minimap_min_y, maxX = -tok::minimap_max_x, maxY = -tok::minimap_max_y;
      for (const GraphNode& gn : gNodes)
      {
         if (gn.hiddenByGroup)
            continue;
         minX = std::min(minX, gn.liveX); maxX = std::max(maxX, gn.liveX + kNodeW);
         minY = std::min(minY, gn.liveY); maxY = std::max(maxY, gn.liveY + kNodeH);
      }

      const ImVec2 viewWorldTL = ed::ScreenToCanvas(gGraphScreenTL);
      const ImVec2 viewWorldBR = ed::ScreenToCanvas(
         ImVec2(gGraphScreenTL.x + gGraphScreenSize.x, gGraphScreenTL.y + gGraphScreenSize.y));

      const float worldW = std::max(1.0f, maxX - minX);
      const float worldH = std::max(1.0f, maxY - minY);
      const float margin = tok::space_2_5;
      // Uniform, not per-axis: a per-axis fit would stretch node rectangles
      // and make the layout unrecognisable against the real canvas.
      const float scale = std::min((w - margin * tok::minimap_ratio) / worldW, (h - margin * tok::minimap_ratio) / worldH);

      auto toMinimap = [&](ImVec2 world) -> ImVec2
      {
         return ImVec2(origin.x + margin + (world.x - minX) * scale,
                       origin.y + margin + (world.y - minY) * scale);
      };

      const CategoryColors::UiTheme& t = CategoryColors::CurrentUiTheme();
      const bool isLight = (ColourMath::Luma709(t.windowBg.r, t.windowBg.g, t.windowBg.b) > 0.5f);

      // Own transparent overlay window (drawn while the editor is suspended): has its own draw list so
      // imgui-node-editor's splitter never overwrites or clips it, while every popup and menu still renders above it.
      if (gGraphScreenSize.x < w + pad || gGraphScreenSize.y < h + pad)
         return;
      if (!PanelFrame::BeginOverlay("##minimap_overlay", origin, ImVec2(w, h)))
         return;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(origin, ImVec2(origin.x + w, origin.y + h),
                        IM_COL32((int)(t.panelBg.r * tok::minimap_shade), (int)(t.panelBg.g * tok::minimap_shade), (int)(t.panelBg.b * tok::minimap_shade), (int)(gMinimapOpacity * tok::minimap_shade)), tok::radius_control);
      dl->AddRect(origin, ImVec2(origin.x + w, origin.y + h),
                  IM_COL32((int)(t.border.r * tok::minimap_shade), (int)(t.border.g * tok::minimap_shade), (int)(t.border.b * tok::minimap_shade), tok::minimap_outline_alpha_sm), tok::radius_control, 0, tok::minimap_stroke);

      for (const GraphNode& gn : gNodes)
      {
         if (gn.hiddenByGroup)
            continue;
         const ImVec2 a = toMinimap(ImVec2(gn.liveX, gn.liveY));
         const ImVec2 b = toMinimap(ImVec2(gn.liveX + kNodeW, gn.liveY + kNodeH));
         const bool selected = ed::IsNodeSelected(gn.NodeId());
         dl->AddRectFilled(a, b, selected ? tok::Role(tok::col::role_modulation, tok::minimap_fill_alpha_lg) : tok::Role(tok::col::accent_light_muted, tok::minimap_fill_alpha_sm), tok::radius_cell);
         if (FindIsMatch(gn.index))
            dl->AddRect(ImVec2(a.x - tok::minimap_gap, a.y - tok::minimap_gap), ImVec2(b.x + tok::minimap_gap, b.y + tok::minimap_gap),
                        ImGui::GetColorU32(AccentEmphasisSelected()), tok::minimap_radius, 0, tok::minimap_outline_stroke_lg);
         if (selected)
         {
            // Selection must read as more than a hue swap (HIG focus/selection
            // guidance) - add a bright outline so it's legible for colorblind
            // users and in poor viewing conditions, on top of the color change.
            dl->AddRect(a, b, isLight ? tok::Base(tok::col::edge_lo) : tok::Base(tok::col::ink_white), tok::minimap_radius, 0, tok::minimap_outline_stroke_sm);
         }
      }

      // The current viewport, outlined - the one thing a static "map" view
      // gives you that scrolling around by feel does not. Clipped to the
      // panel: a viewport far outside the node bounds (unfit, or zoomed out
      // past every node) still draws as much of its edge as overlaps rather
      // than being allowed to warp the map's own scale.
      {
         dl->PushClipRect(origin, ImVec2(origin.x + w, origin.y + h), true);
         const ImVec2 a = toMinimap(viewWorldTL);
         const ImVec2 b = toMinimap(viewWorldBR);
         dl->AddRect(a, b, isLight ? tok::Base(tok::col::edge_lo, tok::minimap_outline_alpha_lg) : tok::Base(tok::col::ink_white, tok::minimap_outline_alpha_lg), tok::minimap_radius, 0, tok::minimap_outline_stroke_sm);
         dl->PopClipRect();
      }

      // Click or drag inside the minimap to jump to whatever node is nearest
      // that point - there is no public API to pan to an arbitrary empty
      // spot, only to navigate to a node, so this snaps to the closest one.
      ImGui::SetCursorScreenPos(origin);
      UiInteract::Hit("##minimap", ImVec2(w, h));
      if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
      {
         const ImVec2 mouse = ImGui::GetMousePos();
         const float worldX = minX + (mouse.x - origin.x - margin) / scale;
         const float worldY = minY + (mouse.y - origin.y - margin) / scale;

         const GraphNode* nearest = nullptr;
         float bestDist = 1e18f;
         for (const GraphNode& gn : gNodes)
         {
            if (gn.hiddenByGroup)
               continue;
            const float dx = (gn.liveX + kNodeW * 0.5f) - worldX;
            const float dy = (gn.liveY + kNodeH * 0.5f) - worldY;
            const float dist = dx * dx + dy * dy;
            if (dist < bestDist) { bestDist = dist; nearest = &gn; }
         }
         if (nearest != nullptr)
         {
            ed::SelectNode(nearest->NodeId());
            ed::NavigateToSelection(false, 0.0f);
         }
      }
      PanelFrame::EndOverlay();
   }
   // ui-content-end
}
