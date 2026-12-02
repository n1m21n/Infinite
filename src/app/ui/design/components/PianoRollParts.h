// PianoRollParts: the drawn look of the Piano Roll's clip strip blocks and its drop notice. Which clips exist, what
// is selected and what a drop did stay in PianoRollPanel; these only paint. B3 of docs/plans/one-kit: chrome lives in the kit.
#pragma once
#include "app/ui/design/TokenColors.h"
#include "app/ui/design/Tokens.gen.h"
#include "imgui.h"

namespace PianoRollParts
{
   inline ImU32 Ink(float a) { return ImGui::GetColorU32(ImGuiCol_Text, a); }

   // One clip on the strip above the roll: its colour (fainter when off, fuller when selected), a ring when selected.
   inline void ClipBlock(ImDrawList* dl, ImVec2 a, ImVec2 b, const ImVec4& col, bool enabled, bool selected)
   {
      dl->AddRectFilled(a, b, tok::WithAlpha(col, enabled ? (selected ? tok::piano_roll_clip_strip_shade_lg : tok::piano_roll_clip_strip_shade_sm) : tok::piano_roll_fill_alpha_lg),
                        tok::radius_control);
      if (selected)
         dl->AddRect(a, b, Ink(tok::piano_roll_outline_shade_sm), tok::radius_control);
   }
   // The clip's name, clipped to its block and centred on its height.
   inline void ClipName(ImDrawList* dl, ImVec2 a, ImVec2 b, const char* name)
   {
      dl->PushClipRect(a, b, true);
      dl->AddText(ImVec2(a.x + tok::space_1, (a.y + b.y - ImGui::GetFontSize()) * 0.5f), Ink(tok::piano_roll_text_shade_lg), name);
      dl->PopClipRect();
   }
   // What a file drop did, in the roll's top-left corner until the next click.
   inline void DropNotice(ImDrawList* dl, ImVec2 at, const char* text) { dl->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), text); }
}
