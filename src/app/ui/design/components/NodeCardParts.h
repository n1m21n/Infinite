// NodeCardParts: the drawn look of a node card's own small pieces on the Stage - the info lines that stand in for a
// preview (scene and geometry nodes), the particle gizmo, the "mod" / "pal" tags on a collapsed card, and the unit
// caption inside a field's right edge. What a card shows and when stays in StageNodeBodies; these only paint.
// B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"
#include "imgui_node_editor.h"

namespace NodeCardParts
{
   // The frame of a folded card (a collapsed group): its fill, its own colour round the edge and that edge's width.
   inline void PushFoldedCard(ImU32 fill, ImU32 edge, float edgeW)
   {
      namespace ed = ax::NodeEditor;
      ed::PushStyleColor(ed::StyleColor_NodeBg, ImGui::ColorConvertU32ToFloat4(fill));
      ed::PushStyleColor(ed::StyleColor_NodeBorder, ImGui::ColorConvertU32ToFloat4(edge));
      ed::PushStyleVar(ed::StyleVar_NodeBorderWidth, edgeW);
   }
   inline void PopFoldedCard()
   {
      namespace ed = ax::NodeEditor;
      ed::PopStyleVar();
      ed::PopStyleColor(2);
   }

   // Info lines in place of a preview: the first in title ink, the rest in dim ink.
   inline ImU32 TitleInk(bool light) { return light ? tok::Base(tok::col::surface_lo) : tok::Base(tok::col::surface_hi); }
   inline ImU32 DimInk(bool light) { return light ? tok::Base(tok::col::edge_lo_pale) : tok::Base(tok::col::edge_mid); }
   inline void InfoLine(ImDrawList* dl, ImVec2 at, bool title, bool light, const char* text) { dl->AddText(at, title ? TitleInk(light) : DimInk(light), text); }

   // Particle system gizmo: a small scatter of dots round `c`.
   inline void ParticleGizmo(ImDrawList* dl, ImVec2 c, ImU32 col)
   {
      static const float kDots[7][3] = { {-12,6,1.5f}, {-6,-5,2.0f}, {0,3,1.5f}, {4,-8,1.5f}, {9,2,2.0f}, {13,-4,1.5f}, {-2,10,1.0f} };
      for (const auto& d : kDots)
         dl->AddCircleFilled(ImVec2(c.x + d[0], c.y + d[1] * tok::stage_node_bodies_ratio), d[2], col);
   }

   enum class Tag { Mod, Palette };
   // A collapsed card's tag ("mod" in modulation colour, "pal" in teal): a small plate of `size` at `p` with its word.
   inline void CardTag(ImDrawList* dl, ImVec2 p, ImVec2 size, Tag kind, bool light, const char* text)
   {
      const bool mod = kind == Tag::Mod;
      const ImU32 bg = mod ? (light ? tok::Base(tok::col::surface_hi_light, tok::stage_node_fill_alpha_lg) : tok::Base(tok::col::surface_lo_light_cool_fixed, tok::stage_node_fill_alpha_sm))
                           : (light ? tok::Base(tok::col::accent_alt_light_warm_fixed, tok::stage_node_fill_alpha_lg) : tok::Base(tok::col::surface_lo_light_warm_fixed, tok::stage_node_fill_alpha_sm));
      const ImU32 fg = mod ? (light ? tok::Base(tok::col::text_warn_deep_fixed) : tok::Base(tok::col::role_modulation))
                           : (light ? tok::Base(tok::col::state_ok_deep_lo) : tok::Base(tok::col::viz_teal_light_muted));
      dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), bg, tok::stage_node_bodies_radius);
      dl->AddText(ImVec2(p.x + tok::space_1, p.y + 1.0f), fg, text);
   }

   // A unit caption inside the last item's right edge, in dimmed text ink.
   inline void FieldUnit(const char* unit)
   {
      const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
      const ImVec2 ts = ImGui::CalcTextSize(unit);
      ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      dim.w *= tok::stage_node_w;
      ImGui::GetWindowDrawList()->AddText(ImVec2(mx.x - ts.x - tok::space_2, mn.y + (mx.y - mn.y - ts.y) * 0.5f), ImGui::GetColorU32(dim), unit);
   }
}
