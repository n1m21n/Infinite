// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/ui/design/components/FieldWell.h"
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
// ---- text -------------------------------------------------------------

void EndTextEdit(Scene2DNode* doc)
{
   Layer* l = doc->FindLayer(sTextEdit);
   sTextEdit = 0;
   if (l != nullptr && l->kind == Kind::Text && sTextNew && sTypeMask)
   {
      // Type Mask: the session's text layer becomes the selection, all in its one step.
      const int id = l->id;
      std::string err;
      if (doc->TypeMaskSelect(id, sTypeMaskOp, &err))
      {
         PruneSelection(doc);
         // Steps the edit pushed after "Type Mask" fold into it (its snapshot is the state before the session).
         while (gUndoStack.size() > sTextUndo0 + 1)
            gUndoStack.pop_back();
         if (gUndoStack.size() == sTextUndo0 + 1)
            gUndoStack.back().label = "Type Mask";
      }
      sTextNew = sTextStep = false;
      return;
   }
   if (l != nullptr && l->kind == Kind::Text && l->text.empty())
   {
      doc->RemoveLayer(l->id);
      PruneSelection(doc);
      // A text box left empty was never made: its undo step goes with it.
      if (sTextNew)
         RollbackUndoTo(sTextUndo0);
   }
   sTextNew = sTextStep = false;
}

void BeginTextEdit(Scene2DNode* doc, int id)
{
   Layer* l = doc->FindLayer(id);
   if (l == nullptr || l->kind != Kind::Text)
      return;
   if (sTextEdit != 0 && sTextEdit != id)
      EndTextEdit(doc);
   sTextEdit = id;
   sTextFocus = true;
   sTextBuf = l->text;
   sTextSelLo = std::string::npos;
   sTextSelA = sTextSelB = 0;
   SelectOnly(id);
}

void TextClick(Scene2DNode* doc, ImVec2 mouse)
{
   if (sTextEdit != 0)
      EndTextEdit(doc);
   // Type Mask always types new text; a click on a text layer does not edit it.
   Layer* hit = sTypeMask ? nullptr : doc->FindLayer(HitLayer(doc, sMouseDoc));
   if (hit != nullptr && hit->kind == Kind::Text)
   {
      BeginTextEdit(doc, hit->id);
      sTextStep = true;   // the step is pushed by the first keystroke, so a look without a change leaves none
      return;
   }
   sOp = Op();
   sOp.kind = 15;
   sOp.start = mouse;
   sOp.docStart = sMouseDoc;
   sTypeMaskOp = SelOpFor(ImGui::GetIO());
}

// A click places point text; a drag sets a box the text wraps in.

void TextRelease(Scene2DNode* doc, ImVec2 mouse)
{
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint(Scene2DNode::NewTypeLayerName(sTypeMask, sTypeVertical));
   TakeForeground();
   const bool box = std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) > tok::view2d_box_limit;
   const float x = box ? std::min(sOp.docStart.x, sMouseDoc.x) : sOp.docStart.x;
   const float y = box ? std::min(sOp.docStart.y, sMouseDoc.y) : sOp.docStart.y;
   const int id = PlaceNew(doc, doc->AddTextLayer("", x, y, box ? std::fabs(sMouseDoc.x - sOp.docStart.x) : 0.0f, NewAbove(doc))).id;
   if (Layer* l = doc->FindLayer(id))
   {
      l->font = sFont;
      if (sTextSize > 0.0f)
         l->fontSize = sTextSize;
      l->leading = sLeading;
      l->tracking = sTracking;
      l->align = sTextAlign;
      l->bold = sBold;
      l->italic = sItalic;
      l->underline = sUnder;
      l->caps = sCaps;
      l->vertical = sTypeVertical && !sTypeMask;
      std::copy(sTextC, sTextC + 4, l->textC);
      doc->Commit();
   }
   BeginTextEdit(doc, id);
   sTextNew = true;
   sTextUndo0 = undo0;
}

float TextRunWidth(Scene2DNode* doc, const Layer& l, const std::string& run)
{
   if (run.empty())
      return 0.0f;
   Layer t = l;
   t.id = -77;   // a cache slot of its own
   t.text = run;
   t.boxW = 0.0f;
   int w = 0, h = 0;
   doc->TextSize(t, w, h);
   return (float)w;
}

// History names (PhotoCraft triangle_history_names): a Triangle tool drag is "Triangle Tool"; other drags, and a

// triangle made without the tool, keep "Draw shape". A radius change on a live triangle is "Change Rounded Triangle";

// any other shape's radius edit (a three-point star, a three-sided polygon) stays the card's own "Edit Shape" step.

const char* ShapeDrawName(int shapeKind, bool tool)
{
   return tool && shapeKind == 6 ? "Triangle Tool" : "Draw shape";
}

const char* RadiusEditName(const Shape* picked)
{
   return picked != nullptr && picked->type == Shape::kTriangle ? "Change Rounded Triangle" : nullptr;
}

void UpdateTextMarks(Scene2DNode* doc, const Layer& l, float bw, float bh, int cursor, int selA, int selB)
{
   char num[160];
   std::snprintf(num, sizeof(num), "|%d|%d|%d|%s|%s|%s|%d|%d|%s|%s|", cursor, selA, selB, UiFmt::F2(l.fontSize).c, UiFmt::F2(l.tracking).c, UiFmt::F2(l.boxW).c, l.align,
                 (int)(l.bold | (l.italic << 1) | (l.caps << 3)), UiFmt::F1(bw).c, UiFmt::F1(bh).c);
   const std::string key = l.text + num + l.font;
   if (key == sTextMarks.key)
      return;
   sTextMarks = TextMarks();
   sTextMarks.key = key;
   const std::string& text = l.text;
   cursor = std::clamp(cursor, 0, (int)text.size());
   if (selA > selB)
      std::swap(selA, selB);
   std::vector<std::pair<int, int>> lines;   // [start, end) of each typed line
   for (int a = 0, i = 0; i <= (int)text.size(); i++)
      if (i == (int)text.size() || text[i] == '\n')
      {
         lines.push_back({ a, i });
         a = i + 1;
      }
   const float bar = TextRunWidth(doc, l, "|");
   // The pen's place after `n` bytes of a line: a closing bar keeps trailing spaces in the measure.
   auto advance = [&](const std::pair<int, int>& ln, int n)
   {
      return n <= 0 ? 0.0f : std::max(0.0f, TextRunWidth(doc, l, text.substr(ln.first, n) + "|") - bar);
   };
   const float rowH = bh / (float)lines.size();
   for (size_t i = 0; i < lines.size(); i++)
   {
      const std::pair<int, int>& ln = lines[i];
      const float lineW = TextRunWidth(doc, l, text.substr(ln.first, ln.second - ln.first));
      const float left = l.align == 1 ? (bw - lineW) * 0.5f : l.align == 2 ? bw - lineW : 0.0f;
      const float y0 = rowH * (float)i, y1 = rowH * (float)(i + 1);
      if (cursor >= ln.first && cursor <= ln.second)
      {
         sTextMarks.caret[0] = left + advance(ln, cursor - ln.first);
         sTextMarks.caret[1] = y0;
         sTextMarks.caret[2] = y1;
      }
      if (selB > selA && selB > ln.first && selA <= ln.second)
      {
         const int a = std::max(selA, ln.first), b = std::min(selB, ln.second);
         const float xa = left + advance(ln, a - ln.first);
         // A selected line break shows as a sliver past the line's end.
         const float xb = left + advance(ln, b - ln.first) + (selB > ln.second ? std::max(2.0f, l.fontSize * tok::view2d_text_marks_ratio) : 0.0f);
         sTextMarks.sel.push_back({ xa, y0, xb, y1 });
      }
   }
}

// Paragraph / Character Styles: a list like the History panel's. Click applies (to the on-canvas selection, else the

// whole layer); "+" makes a style from the text; right-click: clear overrides, redefine, duplicate, delete.

// "Name+" marks text with local overrides.

void TypeStyleList(Scene2DNode* doc, Layer* l, bool para)
{
   const Scene2DNode::TextStyles& ts = doc->TypeStyles();
   const bool sel = sTextEdit == l->id && sTextSelA < sTextSelB && sTextSelB <= l->text.size();
   const size_t at = sTextEdit == l->id ? std::min(sTextSelA, l->text.size()) : 0;
   const size_t a = sel ? sTextSelA : 0, b = sel ? sTextSelB : 0;
   const std::vector<Scene2DNode::TextRun> runs = Scene2DNode::CharRuns(*l);
   const uint32_t cur = para ? l->paraStyle : runs[Scene2DNode::RunAt(runs, at)].st.charStyle;
   const std::string label = doc->StyleLabel(l->id, at, para);
   std::string err;
   auto refused = [&](size_t undo0)
   {
      RollbackUndoTo(undo0);   // a refused style command is no step
      if (!err.empty())
         Notices::Post(Notices::Level::Warning, "view2d.typestyle", T("Can't change the style"), T(err.c_str()));
   };
   if (TextChip(para ? L("New style##v2dpstnew") : L("New style##v2dcstnew"), false, T("A style from the text at the caret"), sFieldW))
   {
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint(para ? "New paragraph style" : "New character style");
      uint32_t id = 0;
      if (para ? doc->NewParaStyle(l->id, at, id, &err) : doc->NewCharStyle(l->id, at, id, &err))
         Touch();
      else
         refused(undo0);
   }
   const float rowH = MenuParts::kRow - ImGui::GetStyle().ItemSpacing.y;
   std::vector<std::pair<uint32_t, std::string>> rows;
   rows.push_back({ 0, para ? ts.basic.name : std::string(Scene2DNode::kNoCharStyle) });
   if (para)
      for (const Scene2DNode::ParaStyleDef& d : ts.paragraph)
         rows.push_back({ d.id, d.name });
   else
      for (const Scene2DNode::CharStyleDef& d : ts.character)
         rows.push_back({ d.id, d.name });
   enum { kNone, kApply, kClear, kRedefine, kDuplicate, kDelete } act = kNone;
   uint32_t pick = 0;
   for (const auto& [id, name] : rows)
   {
      ImGui::PushID((int)id);
      const bool here = id == cur;
      const std::string text = here && !label.empty() && label.back() == '+' ? name + "+" : name;
      if (ListRow::Row("##tsrow", text.c_str(), here, false, rowH))
      {
         act = kApply;
         pick = id;
      }
      if (MenuParts::BeginContextItem("##tsmenu"))
      {
         if (MenuParts::Item(T("Apply, Clearing Overrides")))
            act = kClear, pick = id;
         if ((para || id != 0) && MenuParts::Item(T("Redefine from Text")))
            act = kRedefine, pick = id;
         if (id != 0 && MenuParts::Item(T("Duplicate")))
            act = kDuplicate, pick = id;
         if (id != 0)
         {
            MenuParts::Separator();
            if (MenuParts::DangerItem(T("Delete")))
               act = kDelete, pick = id;
         }
         MenuParts::EndPopup();
      }
      ImGui::PopID();
   }
   if (act == kNone)
      return;
   static const char* kSteps[] = { "", "Apply style", "Apply style", "Redefine style", "Duplicate style", "Delete style" };
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint(kSteps[act]);
   uint32_t made = 0;
   bool ok = false;
   switch (act)
   {
   case kApply:
   case kClear:
      ok = para ? doc->ApplyParaStyle(l->id, pick, act == kClear) : doc->ApplyCharStyle(l->id, a, b, pick, act == kClear);
      break;
   case kRedefine: ok = doc->RedefineStyle(para, pick, l->id, at); break;
   case kDuplicate: ok = doc->DuplicateStyle(para, pick, made, &err); break;
   case kDelete: ok = doc->DeleteStyle(para, pick); break;
   default: break;
   }
   if (ok)
      Touch();
   else
      refused(undo0);
}

void TypeRange(const Layer* l, size_t& a, size_t& b)
{
   a = b = std::string::npos;
   if (l != nullptr && sTextEdit == l->id && sTextSelA < sTextSelB && sTextSelB <= l->text.size())
   {
      a = sTextSelA;
      b = sTextSelB;
   }
}

std::string TypeMenuPath(const char* leaf)
{
   std::string path;
   for (int hops = 0; hops < 8 && leaf != nullptr && *leaf != 0; hops++)
   {
      const char* parent = nullptr;
      for (const auto& sub : kTypeSubs)
         if (std::strcmp(sub[0], leaf) == 0)
            parent = sub[1];
      if (parent == nullptr)
         return "";
      path = path.empty() ? std::string(leaf) : std::string(leaf) + " > " + path;
      leaf = parent;
   }
   return path;
}

void TypeMenu(Scene2DNode* doc)
{
   using SN = Scene2DNode;
   const bool any = doc->HasTextLayer();
   if (!MenuParts::SubMenu(T(kTypeSubs[0][0]), any))
      return;
   Layer* a = Active(doc);
   const bool text = a != nullptr && a->kind == Kind::Text;
   std::vector<int> ids;
   for (int id : sSel)
      if (const Layer* l = doc->FindLayer(id); l != nullptr && l->kind == Kind::Text)
         ids.push_back(id);
   if (ids.empty() && text)
      ids.push_back(a->id);
   size_t ra = std::string::npos, rb = std::string::npos;
   TypeRange(a, ra, rb);
   SN::RunStyle first;
   if (text)
   {
      const std::vector<SN::TextRun> runs = SN::CharRuns(*a);
      first = runs[SN::RunAt(runs, ra == std::string::npos ? 0 : ra)].st;
   }
   // Warp Text: the warp style and its bend live with the type settings on the Layer tab.
   if (MenuParts::Item(T("Warp Text..."), nullptr, false, text))
   {
      sSel = { a->id };
      sTab = 1;
      sSideOpen = true;
   }
   // Anti-Alias: how the selected type layers' letter edges are shaded (one setting per layer).
   if (MenuParts::SubMenu(T(kTypeSubs[4][0]), !ids.empty()))
   {
      static const char* const kTypeAA[] = { "None", "Sharp", "Crisp", "Strong", "Smooth" };
      static const int kTypeAAMode[] = { SN::kTypeAANone, SN::kTypeAASharp, SN::kTypeAACrisp, SN::kTypeAAStrong, SN::kTypeAASmooth };
      const int now = text ? a->typeAA : -1;
      for (int i = 0; i < SN::kTypeAACount; i++)
         if (MenuParts::Choice(T(kTypeAA[i]), now == kTypeAAMode[i]))
         {
            PushUndoCheckpoint(T("Anti-Alias"));
            for (int id : ids)
               if (Layer* l = doc->FindLayer(id))
                  l->typeAA = kTypeAAMode[i];
            Touch();
         }
      ImGui::EndMenu();
   }
   if (MenuParts::SubMenu(T(kTypeSubs[1][0]), !ids.empty()))
   {
      static const char* kTags[9][2] = { { "liga", "Standard Ligatures" }, { "dlig", "Discretionary Ligatures" },
                                         { "calt", "Contextual Alternates" }, { "frac", "Fractions" }, { "swsh", "Swash" },
                                         { "salt", "Stylistic Alternates" }, { "ordn", "Ordinals" }, { "titl", "Titling Alternates" },
                                         { "ornm", "Ornaments" } };
      for (const auto& t : kTags)
         if (MenuParts::Item(T(t[1]), nullptr, SN::FeatureOn(first, t[0])))
         {
            PushUndoCheckpoint(t[1]);
            doc->SetTypeFeature(ids, t[0], -1, ra, rb);
            Touch();
         }
      if (MenuParts::SubMenu(T(kTypeSubs[2][0])))
      {
         for (int n = 0; n < (int)SN::Numerals::Count; n++)
            if (MenuParts::Item(T(SN::NumeralsLabel((SN::Numerals)n)), nullptr, SN::NumeralsOf(first) == (SN::Numerals)n))
            {
               PushUndoCheckpoint(SN::NumeralsLabel((SN::Numerals)n));
               doc->SetNumerals(ids, (SN::Numerals)n, ra, rb);
               Touch();
            }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T(kTypeSubs[3][0])))
      {
         for (int n = 1; n <= 20; n++)
         {
            char tag[8], label[32];
            std::snprintf(tag, sizeof tag, params::view2d::stylistic_set_tag, n);
            std::snprintf(label, sizeof label, "%s %d", T("Set"), n);
            if (MenuParts::Item(label, nullptr, SN::FeatureOn(first, tag)))
            {
               PushUndoCheckpoint(label);
               doc->SetTypeFeature(ids, tag, -1, ra, rb);
               Touch();
            }
         }
         ImGui::EndMenu();
      }
      ImGui::EndMenu();
   }
   if (MenuParts::SubMenu(T("Kerning"), text))
   {
      static const char* kModes[3] = { "Metrics", "Optical", "Off" };
      for (int m = 0; m < 3; m++)
         if (MenuParts::Item(T(kModes[m]), nullptr, first.kernMode == m))
         {
            PushUndoCheckpoint("Kerning");
            doc->SetRangeKerning(a->id, ra, rb, m, 0.0f);
            Touch();
         }
      ImGui::EndMenu();
   }
   MenuParts::Separator();
   if (MenuParts::Item(T("Increase Size"), Sc("Shift+Ctrl+."), false, text))
   {
      PushUndoCheckpoint("Increase size");
      doc->StepTypeSize(a->id, ra, rb, params::view2d::type_size_step);
      Touch();
   }
   if (MenuParts::Item(T("Decrease Size"), Sc("Shift+Ctrl+,"), false, text))
   {
      PushUndoCheckpoint("Decrease size");
      doc->StepTypeSize(a->id, ra, rb, -params::view2d::type_size_step);
      Touch();
   }
   if (MenuParts::SubMenu(T("Insert Glyph"), text))
   {
      static const char* kGlyphs[] = { "\xE2\x86\x92", "\xE2\x82\xAC", "\xC2\xA9", "\xC2\xAE", "\xE2\x84\xA2", "\xE2\x80\xA2",
                                       "\xE2\x80\x94", "\xE2\x80\x93", "\xE2\x80\xA6", "\xC2\xB0", "\xC2\xB1", "\xC3\x97" };
      for (const char* g : kGlyphs)
         if (MenuParts::Item(g))
         {
            size_t at = sTextEdit == a->id ? sTextSelLo : std::string::npos, to = at;
            if (sTextEdit == a->id && sTextSelA < sTextSelB)
               at = sTextSelA, to = sTextSelB;
            if (sTextEdit != 0)
               EndTextEdit(doc);
            PushUndoCheckpoint("Insert glyph");
            doc->InsertTypeText(a->id, at, to, g);
            Touch();
         }
      ImGui::EndMenu();
   }
   if (MenuParts::Item(T("Paste Lorem Ipsum")))
   {
      const int into = text ? a->id : 0;
      const size_t at = text && sTextEdit == a->id ? sTextSelLo : std::string::npos;
      if (sTextEdit != 0)
         EndTextEdit(doc);
      PushUndoCheckpoint("Paste Lorem Ipsum");
      const int id = doc->PasteLoremIpsum(into, at);
      if (id > 0 && into == 0)
         SelectOnly(id);
      Touch();
   }
   // Point <-> paragraph text, the ink kept in place (Photoshop Type > Convert to Paragraph / Point Text).
   const bool plain = text && a->typeMode == 0;
   if (MenuParts::Item(T("Convert to Paragraph Text"), nullptr, false, plain && a->boxW <= 0.0f))
   {
      if (sTextEdit != 0)
         EndTextEdit(doc);
      PushUndoCheckpoint("Convert to Paragraph Text");
      doc->ConvertTextKind(a->id, true);
      Touch();
   }
   if (MenuParts::Item(T("Convert to Point Text"), nullptr, false, plain && a->boxW > 0.0f))
   {
      if (sTextEdit != 0)
         EndTextEdit(doc);
      PushUndoCheckpoint("Convert to Point Text");
      doc->ConvertTextKind(a->id, false);
      Touch();
   }
   MenuParts::Separator();
   const std::vector<std::string> missing = doc->MissingFonts();
   // The active type layer's font warnings, shown as disabled lines above the fix.
   if (text)
      for (const std::string& w : doc->TypeWarnings(a->id))
         MenuParts::Item(w.c_str(), nullptr, false, false);
   if (MenuParts::Item(T("Replace All Missing Fonts"), nullptr, false, !missing.empty()))
   {
      PushUndoCheckpoint("Replace missing fonts");
      doc->ReplaceMissingFonts({}, params::view2d::fallback_font);
      Touch();
   }
   if (MenuParts::Item(T("Update All Text Layers")))
   {
      PushUndoCheckpoint("Update text layers");
      doc->UpdateAllTextLayers();
      Touch();
   }
   if (MenuParts::Item(T("Save Default Type Styles"), nullptr, false, text))
      doc->SaveDefaultTypeStyle(a->id);
   if (MenuParts::Item(T("Load Default Type Styles"), nullptr, false, text && doc->HasDefaultTypeStyle()))
   {
      PushUndoCheckpoint("Load default type styles");
      doc->LoadDefaultTypeStyle(a->id);
      Touch();
   }
   MenuParts::Separator();
   if (MenuParts::SubMenu(T("Check Spelling"), any))
   {
      const std::vector<SN::Misspelling> bad = doc->CheckSpelling(ids, sSpellIgnore);
      if (bad.empty())
         MenuParts::Item(T("No misspelled words"), nullptr, false, false);
      for (size_t i = 0; i < bad.size() && i < params::view2d::spell_menu_max; i++)
      {
         const SN::Misspelling& m = bad[i];
         if (!MenuParts::SubMenu((m.word + "##v2dsp" + std::to_string(i)).c_str()))
            continue;
         for (const std::string& sg : m.suggestions)
         {
            if (MenuParts::Item((std::string(T("Change to")) + " " + sg).c_str()))
            {
               PushUndoCheckpoint("Change spelling");
               doc->SpellChange(m.layer, m.start, m.end, m.word, sg);
               Touch();
            }
            if (MenuParts::Item((std::string(T("Change All to")) + " " + sg).c_str()))
            {
               PushUndoCheckpoint("Change all spelling");
               doc->SpellChangeAll(ids, m.word, sg);
               Touch();
            }
         }
         MenuParts::Separator();
         if (MenuParts::Item(T("Ignore All")))
            sSpellIgnore.insert(m.word);
         if (MenuParts::Item(T("Add to Dictionary")))
            SN::AddToDictionary(m.word);
         ImGui::EndMenu();
      }
      ImGui::EndMenu();
   }
   ImGui::EndMenu();
}

void DrawTextEditor(Scene2DNode* doc)
{
   Layer* l = doc->FindLayer(sTextEdit);
   if (l == nullptr || l->kind != Kind::Text)
   {
      sTextEdit = 0;
      return;
   }
   float bw = 1, bh = 1;
   doc->LayerBox(*l, bw, bh);
   ImVec2 c[4] = { BoxScreen(doc, *l, 0, 0), BoxScreen(doc, *l, bw, 0), BoxScreen(doc, *l, bw, bh), BoxScreen(doc, *l, 0, bh) };
   ImDrawList* dl = ImGui::GetWindowDrawList();
   dl->AddPolyline(c, tok::view2d_line_num_points_md, Hex(kOutline), ImDrawFlags_Closed, 1.0f);
   // Type in place: the layer itself shows the text, so the input sits invisibly over the layer's box and
   // only a caret is drawn (one copy of the text, not two).
   const ImVec2 bmn(std::min(std::min(c[0].x, c[1].x), std::min(c[2].x, c[3].x)), std::min(std::min(c[0].y, c[1].y), std::min(c[2].y, c[3].y)));
   const ImVec2 bmx(std::max(std::max(c[0].x, c[1].x), std::max(c[2].x, c[3].x)), std::max(std::max(c[0].y, c[1].y), std::max(c[2].y, c[3].y)));
   const float w = std::max(tok::text_min_w, bmx.x - bmn.x), h = std::max(ImGui::GetFrameHeight(), bmx.y - bmn.y);
   const ImVec2 at = bmn;
   const ImVec2 keep = ImGui::GetCursorScreenPos();
   ImGui::SetCursorScreenPos(at);
   ImGui::PushID(sTextEdit);
   if (sTextFocus)
   {
      UiInteract::FocusHere();
      sTextFocus = false;
   }
   const ImU32 clear = tok::U32(tok::transparent);
   ImGui::PushStyleColor(ImGuiCol_Text, clear);
   ImGui::PushStyleColor(ImGuiCol_FrameBg, clear);
   ImGui::PushStyleColor(ImGuiCol_Border, clear);
   ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, clear);
   ImGui::PushStyleColor(ImGuiCol_InputTextCursor, clear);
   ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
   const ImGuiID editId = ImGui::GetID("##v2dtextedit");
   const bool changed = FieldWell::InputTextMultiline("##v2dtextedit", &sTextBuf, ImVec2(w, h), ImGuiInputTextFlags_NoHorizontalScroll);
   const bool editing = ImGui::IsItemActive();
   ImGui::PopStyleVar();
   ImGui::PopStyleColor(5);
   if (changed)
   {
      if (sTextStep)
         PushUndoCheckpoint("Edit text");   // before the layer takes the new text
      sTextStep = false;
      Scene2DNode::EditRunText(*l, sTextBuf, sTextSelLo);   // the new text takes the style before the caret
      Touch();
      doc->LayerBox(*l, bw, bh);
   }
   if (const ImGuiInputTextState* st = ImGui::GetInputTextState(editId); editing && st != nullptr)
   {
      // The caret where the cursor is, and the selection behind the glyphs.
      UpdateTextMarks(doc, *l, bw, bh, st->GetCursorPos(), st->GetSelectionStart(), st->GetSelectionEnd());
      {
         const int c0 = st->GetCursorPos(), s0 = st->GetSelectionStart(), s1 = st->GetSelectionEnd();
         sTextSelA = (size_t)std::max(0, std::min(s0, s1));
         sTextSelB = (size_t)std::max(0, std::max(s0, s1));
         sTextSelLo = s0 != s1 ? sTextSelA : (size_t)std::max(0, c0);
      }
      for (const std::array<float, 4>& r : sTextMarks.sel)
         dl->AddQuadFilled(BoxScreen(doc, *l, r[0], r[1]), BoxScreen(doc, *l, r[2], r[1]), BoxScreen(doc, *l, r[2], r[3]),
                           BoxScreen(doc, *l, r[0], r[3]), Hex(kOutline, tok::view2d_fill_alpha));
      if (std::fmod(AnimNow(), (double)tok::motion_s_blink_period) < tok::motion_s_blink_on)
         dl->AddLine(BoxScreen(doc, *l, sTextMarks.caret[0], sTextMarks.caret[1]),
                     BoxScreen(doc, *l, sTextMarks.caret[0], sTextMarks.caret[2]), Hex(kOutline), tok::stroke_caret);
   }
   sEditMn = ImGui::GetItemRectMin();
   sEditMx = ImGui::GetItemRectMax();
   const bool done = ImGui::IsItemDeactivated();
   ImGui::PopID();
   ImGui::SetCursorScreenPos(keep);
   if (done)
      EndTextEdit(doc);
}

// Pen: Esc/Enter finishes the path. Node: Delete removes the picked item.

bool HandleVectorKeys(Scene2DNode* doc)
{
   auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
   if (sTool == kPen && sPenItem >= 0 && (key(ImGuiKey_Escape) || key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)))
   {
      FinishPen(doc);
      return true;
   }
   if (sTool == kNode && (key(ImGuiKey_Delete) || key(ImGuiKey_Backspace)))
   {
      std::vector<Shape>* items = Items(Active(doc));
      if (PickedItem(doc) != nullptr && items != nullptr)
      {
         PushUndoCheckpoint("Delete shape");
         items->erase(items->begin() + sItem);
         sItem = -1;
         Touch();
         return true;
      }
   }
   return false;
}

   // ui-content-begin: 2D canvas: the document and its on-canvas guides, handles and cursors

void DrawCanvas(Scene2DNode* doc, ImVec2 size)
{
   ImGuiIO& io = ImGui::GetIO();
   // An object selection waiting for the picture's analysis lands here once it is ready.
   AiSelect::Tick(ImGui::GetTime());
   if (doc->AiSelectPoll())
   {
      if (sObjSoftPending)
         doc->ModifySelection(4, 2);
      sObjSoftPending = false;
      Touch();
   }
   else if (sObjSoftPending && !doc->AiSelectWaiting())
      sObjSoftPending = false;   // the analysis failed or found nothing: nothing to soften
   if (sLiveDlg == 1 && doc->LiveBaseChanged())
   {
      LivePreview(doc);   // an object click or Select Subject inside Select and Mask changed what it refines
      Touch();
   }
   if (doc->LensDepthPoll())   // a Lens Blur layer's depth map landed
      Touch();
   if (sLiveDlg == 0 && V2DepthTick(doc))   // an agent's Depth Select whose map was still being made
      Touch();
   EnsureFirstSnapshot(doc);   // Photoshop keeps the opened state as the first snapshot, named after the document
   // A live selection dialog whose bar is gone (another tool, another panel layout) is cancelled.
   if (sLiveDlg != 0 && ImGui::GetFrameCount() - sLiveFrame > 2)
      LiveClose(doc, false);
   const ImVec2 mn = ImGui::GetCursorScreenPos();
   // Chips drawn over the canvas later in the frame (Rasterize?) must be able to take the hover and the click.
   ImGui::SetNextItemAllowOverlap();
   UiInteract::Hit("##view2dcanvas", size,
                          ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
   // A right-click picks what is under the cursor first (Affinity, Figma; Photoshop's Move tool lists the layers
   // there), so the menu offers what applies to that layer. A pixel selection keeps its layer; so does a click
   // on a layer already selected.
   if (MenuParts::ContextClicked() && !doc->HasSelection())
   {
      const ImVec2 p = ToDoc(doc, ImGui::GetIO().MousePos);
      float lo[2] = { p.x, p.y }, hi[2] = { p.x, p.y };
      bool onSel = false;
      for (int id : sSel)
         if (const Layer* l = doc->FindLayer(id))
            onSel |= InkIn(doc, *l, lo, hi);
      if (!onSel)
         ToolTarget(doc, lo, hi);
   }
   if (MenuParts::BeginContextItem("##v2dcanvasmenu"))
   {
      if (FreeTransformOn(doc))
      {
         FreeTransformMenu(doc);   // while transforming, the menu is the transform's (Photoshop)
         MenuParts::EndPopup();
      }
      else
      {
         const bool any = !sSel.empty();
         if (any && MenuParts::Item(T("Cut"), Sc("Ctrl+X"))) sPending.what = Pending::Cut;
         if (any && MenuParts::Item(T("Copy"), Sc("Ctrl+C"))) sPending.what = Pending::Copy;
         if (any && MenuParts::Item(T("Copy Merged"), Sc("Shift+Ctrl+C"))) sPending.what = Pending::CopyMerged;
         if (MenuParts::Item(T("Paste"), Sc("Ctrl+V"))) sPending.what = Pending::Paste;
         if (any && MenuParts::Item(T("Duplicate"), Sc("Ctrl+J"))) sPending.what = Pending::Duplicate;
         if (any && MenuParts::SubMenu(T("Duplicate To")))
         {
            // Photoshop's Duplicate Layer > Destination: another open document, or a new one.
            const GraphNode* self = DocGraphNode();
            for (GraphNode& gn : gNodes)
               if (&gn != self && dynamic_cast<Scene2DNode*>(gn.node.get()) != nullptr)
                  if (MenuParts::Item((DocLabel(&gn) + "##v2ddupto" + std::to_string(gn.uid)).c_str()))
                  {
                     sPending.what = Pending::DupToDoc;
                     sPending.uid = gn.uid;
                  }
            MenuParts::Separator();
            if (MenuParts::Item(T("New Document")))
            {
               sPending.what = Pending::DupToDoc;
               sPending.uid = 0;
            }
            ImGui::EndMenu();
         }
         MenuParts::Check(T("Add \"copy\" to Copies"), &Scene2DNode::sCopySuffix);
         MenuParts::Check(T("Default Masks on Fill Layers"), &Scene2DNode::sDefaultFillMasks);
         if (SelectionActsOnPixels(doc))
            if (MenuParts::Item(T("Layer via Cut"), Sc("Shift+Ctrl+J")))
            {
               PushUndoCheckpoint("Layer via cut");
               if (const int nid = SelectionToLayer(doc, true))
                  SelectOnly(nid);
            }
         if (any && MenuParts::Item(T("Free Transform"), Sc("Ctrl+T"), FreeTransformOn(doc)))
            FreeTransformOn(doc) ? EndFreeTransform(doc, true) : BeginFreeTransform(doc);
         if (any)
            TransformSubMenu(doc);
         MenuParts::Separator();
         // What the active layer is decides what else is offered: pixels, image, text, shapes, group, fill or adjustment.
         if (Layer* k = Active(doc))
         {
            const bool picked = any && sSel.size() == 1;
            if (doc->HasSelection())
            {
               if (k->kind != Kind::Group && MenuParts::Item(T("Mask from Selection"))) sPending.what = Pending::MaskFromSel;
               if (MenuParts::Item(T("Deselect"), Sc("Ctrl+D")))
               {
                  SelStep("Deselect");
                  doc->Deselect();
               }
               if (MenuParts::Item(T("Invert Selection"), Sc("Shift+Ctrl+I")))
               {
                  SelStep("Invert selection");
                  doc->InvertSelection();
               }
               if (MenuParts::Item(T("Crop to Selection"))) CropToSelection(doc);
            }
            // One Fill.. row: it fills the selection, or a pixel layer whole (tool-layer-matrix.md).
            if ((doc->HasSelection() || k->kind == Kind::Paint) && MenuParts::Item(T("Fill..."), "Shift+F5")) sFillAsk = true;
            switch (k->kind)
            {
               case Kind::Paint:
                  if (picked && MenuParts::Item(T("Convert to Draw Node"))) sPending.what = Pending::ToDraw;
                  break;
               case Kind::Node:
                  if (!k->HasSkin() && MenuParts::Item(T("Rasterize Layer")))
                     EnsurePixels(doc);
                  if (doc->CanTakeBelow(*k) && MenuParts::Item(T("Effect on Below"), nullptr, k->below)) sPending.what = Pending::LayerBelow;
                  NodeChoiceMenu(T("Replace with"), doc, Pending::ReplaceNode, k->uid);
                  break;
               case Kind::Text:
                  if (picked && MenuParts::Item(T("Edit Text"))) BeginTextEdit(doc, k->id);
                  if (MenuParts::Item(T("Rasterize Layer"))) RasterizeLayer(doc, k->id);
                  if (MenuParts::Item(T("Convert to Shapes"))) sPending.what = Pending::ToShapes;
                  if (MenuParts::Item(T("Convert to Text Node"))) sPending.what = Pending::ToText;
                  break;
               case Kind::Vector:
                  if (MenuParts::Item(T("Edit Vector Points (A)"), nullptr, sTool == kNode))
                  {
                     sTool = kNode;
                     sVecTarget = 0;
                     if (sItem < 0 && !k->shapes.empty())
                     {
                        sItem = (int)k->shapes.size() - 1;
                        sItemLayer = k->id;
                     }
                  }
                  if (Shape* pk = PickedItem(doc))
                  {
                     if (pk->type != Shape::kPath && pk->type != Shape::kSvg && MenuParts::Item(T("Convert Shape to Path")))
                     {
                        PushUndoCheckpoint("Convert to path");
                        Scene2DNode::ShapeToPath(*pk);
                        sTool = kNode;
                        Touch();
                     }
                     if (pk->type != Shape::kSvg && MenuParts::SubMenu(T("Deform Shape")))
                     {
                        if (MenuParts::Item(T("Subdivide Path"))) { PushUndoCheckpoint("Subdivide path"); Scene2DNode::SubdividePath(*pk); sTool = kNode; Touch(); }
                        if (pk->type == Shape::kPath && MenuParts::Item(T("Simplify Path"))) { PushUndoCheckpoint("Simplify path"); Scene2DNode::SimplifyShape(*pk, 1.0f); sTool = kNode; Touch(); }
                        if (MenuParts::Item(T("Wave"))) { PushUndoCheckpoint("Wave deform"); Scene2DNode::DeformShape(*pk, 0, 18.0f, 2.0f); sTool = kNode; Touch(); }
                        if (MenuParts::Item(T("Roughen"))) { PushUndoCheckpoint("Roughen deform"); Scene2DNode::DeformShape(*pk, 1, 10.0f, 2.0f); sTool = kNode; Touch(); }
                        if (MenuParts::Item(T("Twist"))) { PushUndoCheckpoint("Twist deform"); Scene2DNode::DeformShape(*pk, 2, 24.0f, 1.5f); sTool = kNode; Touch(); }
                        if (MenuParts::Item(T("Bulge"))) { PushUndoCheckpoint("Bulge deform"); Scene2DNode::DeformShape(*pk, 3, 28.0f, 1.0f); sTool = kNode; Touch(); }
                        ImGui::EndMenu();
                     }
                  }
                  if (MenuParts::Item(T("Layer Effects & Styles...")))
                  {
                     sTab = 1;
                     sSideOpen = true;
                  }
                  if (MenuParts::Item(T("Rasterize Layer"))) RasterizeLayer(doc, k->id);
                  if (MenuParts::Item(T("Convert to Sketch Node"))) sPending.what = Pending::ToSketch;
                  break;
               case Kind::Group:
                  if (MenuParts::Item(T("Ungroup"), Sc("Shift+Ctrl+G"))) sPending.what = Pending::Ungroup;
                  if (MenuParts::Item(T("Flatten Group"))) sPending.what = Pending::FlattenGroup;
                  if (MenuParts::Item(T("Select Layer Pixels"))) SelectLayerPixels(doc, k->id, Scene2DNode::kSelNew);
                  break;
               case Kind::Fill:
               case Kind::Adjust:
                  // A fill or adjustment has no pixels of its own: its settings live on the Layer tab.
                  if (MenuParts::Item(k->kind == Kind::Fill ? T("Edit Fill...") : T("Edit Adjustment...")))
                  {
                     sTab = 1;
                     sSideOpen = true;
                  }
                  break;
               default: break;
            }
            if (k->kind != Kind::Group)
            {
               if (!k->HasPixelMask() && MenuParts::Item(T("Add Layer Mask")))
                  sPending.what = doc->HasSelection() ? Pending::MaskFromSel : Pending::AddMask;
               if (!k->HasPixelMask() && doc->HasSelection() && MenuParts::Item(T("Hide Selection"))) sPending.what = Pending::HideSel;
               if (k->kind == Kind::Paint && MenuParts::Item(T("Mask from Transparency"))) sPending.what = Pending::MaskFromAlpha;
               if (MenuParts::Item(T("Mask All Objects"), nullptr, false, !doc->AiSelectWaiting())) sPending.what = Pending::MaskObjects;
               if (k->HasPixelMask() && MenuParts::Item(T("Delete Layer Mask"))) sPending.what = Pending::RemoveMask;
            }
            MenuParts::Separator();
         }
         NodeChoiceMenu(T("Add Node as Layer"), doc, Pending::AddNode, 0);
         MenuParts::Separator();
         if (any && MenuParts::Item(T("Group"), Sc("Ctrl+G"))) sPending.what = Pending::Group;
         LinkItems(doc);
         // Arrange as one submenu, as Photoshop's Layer > Arrange and Affinity's Arrange.
         if (any && MenuParts::SubMenu(T("Arrange")))
         {
            if (MenuParts::Item(T("Bring to Front"), Sc("Shift+Ctrl+]"))) Restack(doc, 3);
            if (MenuParts::Item(T("Bring Forward"), Sc("Ctrl+]"))) Restack(doc, 1);
            if (MenuParts::Item(T("Send Backward"), Sc("Ctrl+["))) Restack(doc, 0);
            if (MenuParts::Item(T("Send to Back"), Sc("Shift+Ctrl+["))) Restack(doc, 2);
            if (MenuParts::Item(T("Reverse"), nullptr, false, sSel.size() > 1))
            {
               const size_t undo0 = gUndoStack.size();
               PushUndoCheckpoint("Reverse layers");
               if (!doc->ReverseLayers(sSel))
                  RollbackUndoTo(undo0);
               Touch();
            }
            ImGui::EndMenu();
         }
         MenuParts::Separator();
         SelectionMenu(doc);
         PathsMenu(doc);
         TypeMenu(doc);
         SnapshotsMenu(doc);
         PhotoMenus(doc);
         if (MenuParts::Item(T("Select All Layers"), Sc("Ctrl+A")))
         {
            sSel.clear();
            for (const Layer& l : doc->Layers())
               if (l.parent == 0)
                  sSel.push_back(l.id);
         }
         if (MenuParts::Item(T("Trim Transparent Edges"))) TrimDocument(doc);
         if (MenuParts::Item(T("Trim Top Left Colour"))) TrimByCornerColour(doc, false);
         if (MenuParts::Item(T("Trim Bottom Right Colour"))) TrimByCornerColour(doc, true);
         if (!sSel.empty() && MenuParts::Item(T("Crop and Straighten Photos")))
         {
            PushUndoCheckpoint("Crop and Straighten Photos");
            if (doc->StraightenPhotos(sSel.back()) == 0)
               gUndoStack.pop_back();
         }
         if (MenuParts::Item(T("Fit on Screen"), Sc("Ctrl+0"))) FitView(doc);
         if (MenuParts::Item(T("Actual Pixels"), Sc("Ctrl+1")))
         {
            sZoom = 1.0f;
            sPan = ImVec2(0, 0);
         }
         if (ViewTurned() && MenuParts::Item(T("Reset Rotation"), Sc("Ctrl+Shift+0")))
            TurnViewAbout(doc, -sViewAngle, ImVec2((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f));
         if (any)
         {
            MenuParts::Separator();
            if (MenuParts::Item(T("Delete"), "Delete"))
            {
               if (SelectionActsOnPixels(doc))
                  ClearOrFill(doc, 0);
               else
                  sPending.what = Pending::Delete;
            }
         }
         MenuParts::EndPopup();
   
      }
   }
   SnapshotNameDialog(doc);   // outside the menu, which has closed by the time it shows
   PresetRenameDialog();
   AskDialog(doc);
   GroupOptionsDialog(doc);
   const ImVec2 mp = ImGui::GetIO().MousePos;
   const bool inEditor = sTextEdit != 0 && mp.x >= sEditMn.x && mp.x <= sEditMx.x && mp.y >= sEditMn.y && mp.y <= sEditMx.y;
   const bool onAsk = sRasterAsk != 0 && mp.x >= sRasterAskMn.x && mp.x <= sRasterAskMx.x && mp.y >= sRasterAskMn.y && mp.y <= sRasterAskMx.y;
   const bool hovered = ImGui::IsItemHovered() && !inEditor && !onAsk;
   const ImVec2 mx(mn.x + size.x, mn.y + size.y);
   Scene2DNode::Document& d = doc->Doc();
   const float r = d.rulers ? kRuler : 0.0f;
   sViewMn = ImVec2(mn.x + r, mn.y + r);
   sViewMx = mx;
   const uint64_t fitKey = sDocUid;
   if (sFitFor != fitKey || sFitW != d.w || sFitH != d.h)
   {
      sFitFor = fitKey;
      sFitW = d.w;
      sFitH = d.h;
      sNeedFit = true;
   }
   if (sNeedFit && size.x > tok::view2d_canvas_limit && size.y > tok::view2d_canvas_limit)
   {
      FitView(doc);
      sNeedFit = false;
   }
   ImDrawList* dl = ImGui::GetWindowDrawList();
   dl->PushClipRect(mn, mx, true);
   dl->AddRectFilled(mn, mx, Hex(kPasteboard));
   const ImVec2 a = ToScreen(doc, 0, 0), b = ToScreen(doc, (float)d.w, (float)d.h);
   ImVec2 pq[4];
   DocRect(doc, 0, 0, (float)d.w, (float)d.h, pq);
   // The picture: the Scene 2D's own output, so what is seen here is what renders. A quad, so the view can turn.
   dl->PushClipRect(sViewMn, sViewMx, true);
   if (d.background == 3)
   {
      if (ViewTurned())
         DrawCheckerTurned(dl, doc);
      else
         DrawChecker(dl, a, b);
   }
   const ImVec2 uv[4] = { ImVec2(0, 1), ImVec2(1, 1), ImVec2(1, 0), ImVec2(0, 0) };
   if (const unsigned tex = ProofTexture(doc, sProof, sGamut, sProofTarget))
   {
      // Magnified past 2x the picture shows its pixels as squares (nearest), then the sampler goes back to smooth
      // for every other user of the texture.
      const bool pixels = sZoom >= 2.0f;
      if (pixels)
         dl->AddCallback(&MagFilterCb, (void*)(intptr_t)(tex | tok::view2d_canvas_alpha));  // ui-audit-ok: mask (bit packing: the nearest-filter flag bit on a texture id)
      Thumb::AddQuad(dl, (ImTextureID)(intptr_t)tex, pq[0], pq[1], pq[2], pq[3], uv[0], uv[1], uv[2], uv[3]);
      if (pixels)
      {
         dl->AddCallback(&MagFilterCb, (void*)(intptr_t)tex);
         dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
      }
      if (sZoom >= 8.0f)
      {
         // Pixel grid over the visible part only.
         const ImVec2 c0 = ToDoc(doc, sViewMn), c1 = ToDoc(doc, sViewMx), c2 = ToDoc(doc, ImVec2(sViewMn.x, sViewMx.y)),
                      c3 = ToDoc(doc, ImVec2(sViewMx.x, sViewMn.y));
         const int x0 = std::max(0, (int)std::floor(std::min({ c0.x, c1.x, c2.x, c3.x })));
         const int x1 = std::min(d.w, (int)std::ceil(std::max({ c0.x, c1.x, c2.x, c3.x })));
         const int y0 = std::max(0, (int)std::floor(std::min({ c0.y, c1.y, c2.y, c3.y })));
         const int y1 = std::min(d.h, (int)std::ceil(std::max({ c0.y, c1.y, c2.y, c3.y })));
         const float al = std::min(0.22f, (sZoom - 8.0f) / 24.0f * 0.22f + 0.08f);
         const ImU32 gc = tok::U32(tok::view2d_gc_shade, (int)(al * 255.0f));
         if (x1 - x0 < tok::view2d_canvas_limit_lg && y1 - y0 < tok::view2d_canvas_limit_lg)
         {
            for (int x = x0; x <= x1; x++)
               dl->AddLine(ToScreen(doc, (float)x, (float)y0), ToScreen(doc, (float)x, (float)y1), gc);
            for (int y = y0; y <= y1; y++)
               dl->AddLine(ToScreen(doc, (float)x0, (float)y), ToScreen(doc, (float)x1, (float)y), gc);
         }
      }
   }
   // The selection's marching ants, or the red quick mask, over the picture.
   // Mask view: it ends when its layer stops being the active one or loses its mask.
   if (MaskViewLayer(doc) != 0)
      if (const unsigned mv = doc->MaskViewTexture(sMaskView))
         Thumb::AddQuad(dl, (ImTextureID)(intptr_t)mv, pq[0], pq[1], pq[2], pq[3], uv[0], uv[1], uv[2], uv[3]);
   if (sExtras && (doc->HasSelection() || doc->quickMask) && !(doc->HasSelection() && DrawScreenAnts(dl, doc)))
      if (const unsigned ants = doc->SelectionOverlay((float)AnimNow(), doc->quickMask))
         Thumb::AddQuad(dl, (ImTextureID)(intptr_t)ants, pq[0], pq[1], pq[2], pq[3], uv[0], uv[1], uv[2], uv[3]);
   if (ViewTurned())
      dl->AddPolyline(pq, tok::view2d_line_num_points_md, tok::U32(tok::canvas_shade, tok::view2d_canvas_shade_alpha), ImDrawFlags_Closed, 1.0f);
   else
      dl->AddRect(ImVec2(a.x - tok::space_0_25, a.y - tok::space_0_25), ImVec2(b.x + tok::space_0_25, b.y + tok::space_0_25), tok::U32(tok::canvas_shade, tok::view2d_canvas_shade_alpha));

   if (sExtras && d.grid && d.gridSize > 0.0f)
   {
      const float sub = d.gridSize / (float)std::max(1, d.gridSubdiv);
      if (sub * sZoom >= 4.0f)
      {
         int n = 0;
         for (float x = 0; x <= d.w + 0.01f; x += sub, n++)
            dl->AddLine(ToScreen(doc, x, 0), ToScreen(doc, x, (float)d.h), Hex(kGrid, n % std::max(tok::view2d_grid_shade, d.gridSubdiv) == 0 ? tok::view2d_canvas_line_alpha_lg : tok::view2d_canvas_line_alpha_sm));
         n = 0;
         for (float y = 0; y <= d.h + 0.01f; y += sub, n++)
            dl->AddLine(ToScreen(doc, 0, y), ToScreen(doc, (float)d.w, y), Hex(kGrid, n % std::max(tok::view2d_grid_shade, d.gridSubdiv) == 0 ? tok::view2d_canvas_line_alpha_lg : tok::view2d_canvas_line_alpha_sm));
      }
   }
   if (sExtras && d.guidesOn)
   {
      // The selected guide (View > Guides > Edit Selected Guides) draws heavier.
      auto guideW = [&](bool rowY, int i) { return sGuideSelAxis == (int)rowY && sGuideSel == i ? tok::stroke_scale_2 : tok::stroke_scale_1; };
      for (int i = 0; i < (int)d.guidesX.size(); i++)
         dl->AddLine(ToScreen(doc, d.guidesX[i], -tok::view2d_to_screen_y), ToScreen(doc, d.guidesX[i], tok::view2d_to_screen_y), Hex(kGuide), guideW(false, i));
      for (int i = 0; i < (int)d.guidesY.size(); i++)
         dl->AddLine(ToScreen(doc, -tok::view2d_to_screen_y, d.guidesY[i]), ToScreen(doc, tok::view2d_to_screen_y, d.guidesY[i]), Hex(kGuide), guideW(true, i));
   }
   // View > Show > Target Path: the Work Path's outline.
   if (const Scene2DNode::DocPath* wp = sExtras && sShowTargetPath ? doc->FindPath(Scene2DNode::kWorkPath) : nullptr)
   {
      std::vector<std::vector<float>> lines;
      std::vector<int> ops;
      Scene2DNode::PathPolylines(*wp, lines, ops);
      for (const std::vector<float>& ln : lines)
         for (size_t k = 0; k + 3 < ln.size(); k += 2)
            dl->AddLine(ToScreen(doc, ln[k], ln[k + 1]), ToScreen(doc, ln[k + 2], ln[k + 3]), Hex(kGuide));
   }

   // Symmetry guides while a painting tool is up: the mirror axes, or the radial spokes, through the centre.
   if (d.symmetry > 0 && (sTool == kBrush || sTool == kEraser || sTool == kMixer || RetouchTool(sTool)))
   {
      const float cx = d.w * 0.5f, cy = d.h * 0.5f;
      const ImU32 col = Hex(kGuide, tok::view2d_guide_alpha);
      if (d.symmetry == 1 || d.symmetry == 3)
         dl->AddLine(ToScreen(doc, cx, 0), ToScreen(doc, cx, (float)d.h), col);
      if (d.symmetry == 2 || d.symmetry == 3)
         dl->AddLine(ToScreen(doc, 0, cy), ToScreen(doc, (float)d.w, cy), col);
      if (d.symmetry == 4)
      {
         const int n = std::clamp(d.symN, 2, 32);
         const float r = std::hypot(cx, cy);
         for (int k = 0; k < n; k++)
         {
            const float a = tok::view2d_a_ratio * tok::view2d_canvas_scale_sm * k / n - tok::view2d_a_gap;
            dl->AddLine(ToScreen(doc, cx, cy), ToScreen(doc, cx + std::cos(a) * r, cy + std::sin(a) * r), col);
         }
      }
   }

   const ImVec2 mouse = io.MousePos;
   sMouseIn = hovered;
   sMouseDoc = ToDoc(doc, mouse);
   Layer* active = Active(doc);
   const bool canTransform = sTool == kMove && active != nullptr && active->kind != Kind::Group && active->kind != Kind::Fill && active->kind != Kind::Adjust && sSel.size() == 1 &&
                             Movable(doc, *active) && doc->Shown(*active);

   // Outlines: each selected layer, then the active one's handles.
   if (sTool == kMove)
      for (int id : sSel)
         if (Layer* l = doc->FindLayer(id))
         {
            if (l->kind == Kind::Group)
            {
               float lo[2], hi[2];
               if (doc->Bounds(id, lo, hi))
                  AddDocRect(dl, doc, lo[0], lo[1], hi[0], hi[1], Hex(kOutline));
               continue;
            }
            if (l->kind == Kind::Fill || l->kind == Kind::Adjust)
               continue;
            if (l->kind == Kind::Vector)
            {
               float lo[2], hi[2];
               if (VectorBounds(*l, lo, hi))
               {
                  ImVec2 q[4] = { BoxScreen(doc, *l, lo[0], lo[1]), BoxScreen(doc, *l, hi[0], lo[1]), BoxScreen(doc, *l, hi[0], hi[1]),
                                  BoxScreen(doc, *l, lo[0], hi[1]) };
                  dl->AddPolyline(q, tok::view2d_line_num_points_md, Hex(kOutline), ImDrawFlags_Closed, 1.0f);
               }
               continue;
            }
            float c[8];
            ContentCorners(doc, *l, c);
            ImVec2 q[4];
            for (int i = 0; i < 4; i++)
               q[i] = ToScreen(doc, c[i * 2], c[i * 2 + 1]);
            dl->AddPolyline(q, tok::view2d_line_num_points_md, Hex(kOutline), ImDrawFlags_Closed, 1.0f);
         }
   const bool gizmo3d = canTransform && active->is3d;
   sGizmoHot = -1;
   if (gizmo3d)
   {
      const int h = DrawGizmo3D(dl, doc, *active, mouse, sOp.kind == 16 ? sOp.gizmoAxis : -1);
      sGizmoHot = hovered && sOp.kind == 0 ? h : -1;
   }
   else if (canTransform)
   {
      for (int i = 0; i < 8; i++)
      {
         ImVec2 p;
         HandlePoint(doc, *active, kHandleAt[i][0], kHandleAt[i][1], p);
         dl->AddRectFilled(ImVec2(p.x - tok::view2d_canvas_gap, p.y - tok::view2d_canvas_gap), ImVec2(p.x + tok::view2d_canvas_gap, p.y + tok::view2d_canvas_gap), tok::U32(tok::canvas_ink));
         dl->AddRect(ImVec2(p.x - tok::view2d_canvas_gap, p.y - tok::view2d_canvas_gap), ImVec2(p.x + tok::view2d_canvas_gap, p.y + tok::view2d_canvas_gap), Hex(kOutline));
      }
      const ImVec2 an = ToScreen(doc, active->x, active->y);
      dl->AddCircle(an, tok::view2d_canvas_r, Hex(kOutline), tok::view2d_canvas_segments, tok::view2d_canvas_stroke);
      dl->AddLine(ImVec2(an.x - tok::view2d_line_x, an.y), ImVec2(an.x + tok::view2d_line_x, an.y), Hex(kOutline));
      dl->AddLine(ImVec2(an.x, an.y - tok::view2d_line_x), ImVec2(an.x, an.y + tok::view2d_line_x), Hex(kOutline));
   }
   const bool groupT = !canTransform && GroupTarget(doc);
   if (groupT)
   {
      float lo[2], hi[2];
      if (SelBounds(doc, lo, hi))
      {
         AddDocRect(dl, doc, lo[0], lo[1], hi[0], hi[1], Hex(kOutline));
         for (int i = 0; i < 8; i++)
         {
            const ImVec2 p = GroupHandlePoint(doc, lo, hi, i);
            dl->AddRectFilled(ImVec2(p.x - tok::view2d_canvas_gap, p.y - tok::view2d_canvas_gap), ImVec2(p.x + tok::view2d_canvas_gap, p.y + tok::view2d_canvas_gap), tok::U32(tok::canvas_ink));
            dl->AddRect(ImVec2(p.x - tok::view2d_canvas_gap, p.y - tok::view2d_canvas_gap), ImVec2(p.x + tok::view2d_canvas_gap, p.y + tok::view2d_canvas_gap), Hex(kOutline));
         }
      }
   }
   if (VectorTool(sTool))
      DrawVectorOverlay(dl, doc, mouse, hovered);
   if (sOp.kind == 15)
   {
      const ImVec2 p0 = ToScreen(doc, sOp.docStart.x, sOp.docStart.y);
      if (std::hypot(mouse.x - p0.x, mouse.y - p0.y) > tok::view2d_canvas_limit_md)
         AddDocRect(dl, doc, sOp.docStart.x, sOp.docStart.y, sMouseDoc.x, sMouseDoc.y, Hex(kOutline));
   }
   if (sOp.kind == 1 || sOp.kind == 2)
   {
      for (float x : sSnapX)
         dl->AddLine(ToScreen(doc, x, -tok::view2d_to_screen_y), ToScreen(doc, x, tok::view2d_to_screen_y), Hex(kSmart));
      for (float y : sSnapY)
         dl->AddLine(ToScreen(doc, -tok::view2d_to_screen_y, y), ToScreen(doc, tok::view2d_to_screen_y, y), Hex(kSmart));
   }
   // Shapes being dragged out by the pixel tools.
   const ImU32 ink = tok::U32(tok::canvas_ink, tok::view2d_canvas_ink_alpha), shade = tok::U32(tok::canvas_shade, tok::view2d_ink_alpha);
   DrawToolOverlays(doc, dl, ink, shade);
   if (sOp.kind == 9)
   {
      const ImVec2 e = MarqueeEnd(sOp.docStart, sMouseDoc), s0 = MarqueeStart(sOp.docStart, e);
      if (sMarqueeShape == 1)
      {
         // Traced in document space, so it turns with the view.
         const float cx = (s0.x + e.x) * 0.5f, cy = (s0.y + e.y) * 0.5f;
         const float rx = std::fabs(e.x - s0.x) * 0.5f, ry = std::fabs(e.y - s0.y) * 0.5f;
         ImVec2 ring[64];
         for (int i = 0; i < 64; i++)
            ring[i] = ToScreen(doc, cx + rx * std::cos(i * 6.2831853f / 64.0f), cy + ry * std::sin(i * 6.2831853f / 64.0f));
         dl->AddPolyline(ring, tok::view2d_line_num_points_lg, shade, ImDrawFlags_Closed, tok::view2d_line_stroke_lg);
         dl->AddPolyline(ring, tok::view2d_line_num_points_lg, ink, ImDrawFlags_Closed, 1.0f);
      }
      else
      {
         AddDocRect(dl, doc, s0.x, s0.y, e.x, e.y, shade, 2.5f);
         AddDocRect(dl, doc, s0.x, s0.y, e.x, e.y, ink, 1.0f);
      }
   }
   auto drawPath = [&](const std::vector<float>& pts, bool toMouse)
   {
      std::vector<ImVec2> q;
      for (size_t i = 0; i + 1 < pts.size(); i += 2)
         q.push_back(ToScreen(doc, pts[i], pts[i + 1]));
      if (toMouse)
         q.push_back(mouse);
      if (q.size() >= tok::view2d_canvas_limit_xs_i)
      {
         dl->AddPolyline(q.data(), (int)q.size(), shade, ImDrawFlags_None, tok::view2d_line_stroke_lg);
         dl->AddPolyline(q.data(), (int)q.size(), ink, ImDrawFlags_None, 1.0f);
      }
   };
   if (sOp.kind == 10)
      drawPath(sOp.path, false);
   if (!sPoly.empty())
      drawPath(sPoly, true);
   if (sOp.kind == 17)
   {
      ImVec2 q[4];
      DocRect(doc, sOp.docStart.x, sOp.docStart.y, sMouseDoc.x, sMouseDoc.y, q);
      dl->AddQuadFilled(q[0], q[1], q[2], q[3], tok::U32(tok::canvas_select, tok::view2d_canvas_select_alpha));
      dl->AddPolyline(q, tok::view2d_line_num_points_md, tok::U32(tok::canvas_select, tok::view2d_line_alpha_lg), ImDrawFlags_Closed, 1.0f);
   }
   if (sOp.kind == 8)
   {
      const ImVec2 p0 = ToScreen(doc, sOp.docStart.x, sOp.docStart.y);
      dl->AddLine(p0, mouse, shade, tok::view2d_line_stroke_lg);
      dl->AddLine(p0, mouse, ink, tok::view2d_line_stroke_sm);
      dl->AddCircleFilled(p0, tok::view2d_dot_r, ink);
   }
   if (sTool == kCrop)
   {
      if (!sCropOn)
      {
         sCrop[0] = 0;
         sCrop[1] = 0;
         sCrop[2] = (float)d.w;
         sCrop[3] = (float)d.h;
         sCropOn = true;
      }
      DrawCropOverlay(dl, doc);
   }
   dl->PopClipRect();
   if (d.rulers)
      DrawRulers(dl, doc, mn, mx);

   // ---- input ----
   if (gView2DMenuEdit != 0)
   {
      sPending.what = gView2DMenuEdit == 1 ? Pending::Copy : Pending::Paste;
      gView2DMenuEdit = 0;
   }
   HandleKeys(doc, hovered);
   const bool space = hovered && ImGui::IsKeyDown(ImGuiKey_Space) && !io.WantTextInput;
   const bool panTool = sTool == kHand || space;
   const bool sizeDragHint = BrushTool(sTool) && io.KeyAlt && (io.KeyCtrl || io.KeySuper);
   // Trackpad pinch zooms around the pointer cleanly; two-finger rotation is disabled so pinching never tilts the
   // canvas. On macOS, two-finger scroll pans 1:1 (Ctrl/Cmd/Alt + wheel zooms). Hand tool, Space-drag, middle-drag,
   // and Shift + wheel pan on every OS.
   const double pinchDelta = TrackpadPinchThisFrame();
   if (hovered && std::fabs(pinchDelta) > 0.0005 && sOp.kind == 0)
      ZoomAt(doc, (float)std::clamp(1.0 + pinchDelta, 0.25, 4.0), mouse);
   if (hovered && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
   {
      const bool modZoom = io.KeyCtrl || io.KeySuper || io.KeyAlt;
#ifdef __APPLE__
      if (modZoom)
      {
         sZoomVel += io.MouseWheel * 0.10f;
         sZoomAt = mouse;
      }
      else if (io.KeyShift)
      {
         sPan.x += (io.MouseWheelH + io.MouseWheel) * tok::view2d_canvas_scale;
      }
      else
      {
         sPan.x += io.MouseWheelH * tok::view2d_else_scale_lg;
         sPan.y += io.MouseWheel * tok::view2d_else_scale_lg;
      }
#else
      if (io.KeyShift)
      {
         sPan.x += (io.MouseWheelH + io.MouseWheel) * tok::view2d_canvas_scale;
      }
      else
      {
         sZoomVel += io.MouseWheel * (modZoom ? 0.10f : 0.045f);
         sZoomAt = mouse;
      }
#endif
   }
   if (std::fabs(sZoomVel) > 0.0005f)
   {
      // Ease the zoom in over a few frames so a notched mouse wheel glides instead of jumping.
      const float step = sZoomVel * 0.35f;
      ZoomAt(doc, std::exp(step), sZoomAt);
      sZoomVel -= step;
   }
   else
      sZoomVel = 0.0f;

   // Cursor hints.
   int guideAxis = 0;
   const int hoverGuide = sTool == kMove && hovered ? HoverGuide(doc, mouse, guideAxis) : -1;
   int hoverHandle = !hovered || gizmo3d ? -1 : canTransform ? HoverHandle(doc, *active, mouse) : groupT ? HoverGroupHandle(doc, mouse) : -1;
   // Free transform modes: Rotate turns from any handle, Scale never turns.
   if (FreeTransformOn(doc) && sFreeMode == kFreeScale && hoverHandle == 8)
      hoverHandle = -1;
   else if (FreeTransformOn(doc) && sFreeMode == kFreeRotate && hoverHandle >= 0)
      hoverHandle = 8;
   if (hovered && sOp.kind == 0)
   {
      if (panTool)
         ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      else if (hoverHandle >= 0 && hoverHandle < 8)
         ImGui::SetMouseCursor((hoverHandle % 4) == 1 ? ImGuiMouseCursor_ResizeNS : (hoverHandle % 4) == 3 ? ImGuiMouseCursor_ResizeEW   // ui-audit-ok: model value (prediction lookahead samples / handle index modulo / visible items)
                               : (hoverHandle == 0 || hoverHandle == 4) ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
      else if (hoverHandle == 8)
         ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
      else if (hoverGuide >= 0)
         ImGui::SetMouseCursor(guideAxis == 0 ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
   }
   // Just outside a corner turns the layer: a curved-arrow badge says so (ImGui has no rotate cursor).
   if (hovered && !panTool && ((sOp.kind == 0 && hoverHandle == 8) || sOp.kind == 3 || sOp.kind == 21))
   {
      const ImVec2 c(mouse.x + tok::space_4, mouse.y + tok::space_4);
      const float r = tok::view2d_canvas_r_lg, a0 = -2.6f, a1 = tok::view2d_a1;
      for (int pass = 0; pass < 2; pass++)
      {
         const ImU32 col = pass == 0 ? tok::U32(tok::canvas_shade, tok::view2d_canvas_alpha_lg) : tok::U32(tok::canvas_ink);
         const float th = pass == 0 ? 3.5f : 1.5f;
         dl->PathArcTo(c, r, a0, a1, tok::view2d_arc_segments);
         dl->PathStroke(col, 0, th);
         const ImVec2 tip(c.x + r * std::cos(a1), c.y + r * std::sin(a1));
         const ImVec2 tan(-std::sin(a1), std::cos(a1));   // the way the arc runs at its end
         const ImVec2 nrm(std::cos(a1), std::sin(a1));
         const ImVec2 p1(tip.x - tan.x * tok::view2d_canvas_ratio + nrm.x * tok::view2d_p1_scale, tip.y - tan.y * tok::view2d_canvas_ratio + nrm.y * tok::view2d_p1_scale);
         const ImVec2 p2(tip.x - tan.x * tok::view2d_canvas_ratio - nrm.x * tok::view2d_p1_scale, tip.y - tan.y * tok::view2d_canvas_ratio - nrm.y * tok::view2d_p1_scale);
         if (pass == 0)
            dl->AddTriangleFilled(ImVec2(tip.x + tan.x * tok::view2d_arrow_x_sm, tip.y + tan.y * tok::view2d_arrow_x_sm), p1, p2, col);
         else
            dl->AddTriangleFilled(tip, p1, p2, col);
      }
   }
   if (hovered && !panTool && hoverHandle < 0 && hoverGuide < 0 && sGizmoHot < 0 && !BrushTool(sTool))
   {
      dl->PushClipRect(sViewMn, sViewMx, true);
      DrawToolCursor(dl, mouse);
      dl->PopClipRect();
   }
   if (hovered && (sTool == kClone || sTool == kHeal) && sHaveCloneSrc)
   {
      // Where the stamp copies from: the source point, or (once aligned) the pointer plus the offset.
      const ImVec2 src = sCloneOffsetSet && (sCloneAligned || sOp.kind == 7) ? ToScreen(doc, sMouseDoc.x + sCloneOffset.x, sMouseDoc.y + sCloneOffset.y)
                                         : ToScreen(doc, sCloneSrc.x, sCloneSrc.y);
      dl->PushClipRect(sViewMn, sViewMx, true);
      for (int pass = 0; pass < 2; pass++)
      {
         const ImU32 col = pass == 0 ? tok::U32(tok::canvas_shade, tok::view2d_canvas_alpha_sm) : tok::U32(tok::canvas_ink);
         const float th = pass == 0 ? 3.0f : 1.0f;
         dl->AddLine(ImVec2(src.x - tok::view2d_line_x, src.y), ImVec2(src.x + tok::view2d_line_x, src.y), col, th);
         dl->AddLine(ImVec2(src.x, src.y - tok::view2d_line_x), ImVec2(src.x, src.y + tok::view2d_line_x), col, th);
         dl->AddCircle(src, tok::view2d_canvas_r, col, tok::view2d_ring_segments, th);
      }
      dl->PopClipRect();
   }
   if (sOp.kind != 7)
      sPenN = 0;
   else if (sTool == kBrush && !sSurfaceStroke)
      DrawPredicted(doc, dl);
   if (sTool == kInpaint && !sRemoveQueue.empty())
   {
      // The Remove strokes, waiting or under way, in a see-through red.
      dl->PushClipRect(sViewMn, sViewMx, true);
      const ImU32 ink = Hex(kRemoveInk, tok::view2d_pt_col_color_alpha_mul);
      for (const Scene2DNode::RemoveStroke& st : sRemoveQueue)
      {
         const size_t n = st.Points();
         if (n == 1)
            dl->AddCircleFilled(ToScreen(doc, st.X(0), st.Y(0)), st.Radius() * sZoom, ink);
         ImVec2 last = n > 0 ? ToScreen(doc, st.X(0), st.Y(0)) : ImVec2();
         for (size_t k = 1; k < n; k++)
         {
            const ImVec2 here = ToScreen(doc, st.X(k), st.Y(k));
            dl->AddLine(last, here, ink, st.size * sZoom);
            last = here;
         }
      }
      dl->PopClipRect();
   }
   if (hovered && !panTool && BrushTool(sTool) && ((!io.KeyAlt && (sOp.kind == 0 || sOp.kind == 7 || sOp.kind == 29 || sOp.kind == 30)) || sOp.kind == 28 ||
                                                   (sizeDragHint && sOp.kind == 0)))
   {
      dl->PushClipRect(sViewMn, sViewMx, true);
      DrawBrushCursor(dl, sOp.kind == 28 ? sOp.start : mouse);
      dl->PopClipRect();
   }

   const bool inRulerTop = d.rulers && mouse.y < mn.y + kRuler && mouse.x > mn.x + kRuler;
   const bool inRulerLeft = d.rulers && mouse.x < mn.x + kRuler && mouse.y > mn.y + kRuler;
   const bool sizeDrag = BrushTool(sTool) && io.KeyAlt && (io.KeyCtrl || io.KeySuper) && !space;
   if (hovered && space && !io.KeyShift && (io.KeyCtrl || io.KeySuper || io.KeyAlt) && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
   {
      // Cmd + Space (or Alt + Space) drag scrubs the zoom about the press; a click steps in (Alt: out).
      sOp = Op();
      sOp.kind = 19;
      sOp.start = mouse;
      sOp.zoom0 = sZoom;
      sOp.pan0 = sPan;
   }
   else if (hovered && sizeDrag && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
   {
      // Ctrl + Opt drag on a brush: across sets the size, up and down the hardness (Photoshop's HUD resize).
      sOp = Op();
      sOp.kind = 28;
      sOp.start = mouse;
      sOp.hx = ToolBrush().size;
      sOp.hy = ToolBrush().hardness;
   }
   else if (hovered && space && io.KeyShift && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
   {
      // Shift + Space drag turns the view about its centre (Krita's key; R is Blur / Sharpen here).
      BeginOp(doc, 22, mouse, nullptr);
      sOp.angle0 = sViewAngle;
   }
   else if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (panTool && ImGui::IsMouseClicked(ImGuiMouseButton_Left))))
      BeginOp(doc, 4, mouse, nullptr);
   else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && sAdjPick.key != 0 && sAdjPick.doc == sDocUid &&
            !inRulerTop && !inRulerLeft)
   {
      // Curves / Hue from the picture: the tone (or hue) under the pointer is what the drag moves.
      float c[3] = { 0, 0, 0 };
      const bool under = sAdjPick.point != 0 && PickUnderAdj(doc, sAdjPick.key, sMouseDoc.x, sMouseDoc.y, c, 3);
      if (!under)
         doc->Pick(sMouseDoc.x, sMouseDoc.y, c, 3, 0);
      const int key = sAdjPick.key;
      BeginOp(doc, 23, mouse, "Adjust from picture");
      if (!WithAdjKey(doc, key, [&](auto& x)
      {
         if (sAdjPick.point != 0 && (x.adjType == Scene2DNode::kAdjLevels || x.adjType == Scene2DNode::kAdjCurves))
         {
            // The picture's working values: Levels and Curves run on them (linear in a linear document), so
            // the point is set from the same values it will act on.
            const float disp[3] = { c[0], c[1], c[2] };
            Scene2DNode::PointFromPick(x.adjType, x.adjAmt, x.levels, x.levelsCh, x.adjP, x.curve, x.curveCh, disp, sAdjPick.point, under);
            Touch();
            sAdjPick = AdjPick();
            sOp = Op();
         }
         else if (x.adjType == Scene2DNode::kAdjCurves)
         {
            const int ch = std::clamp(AdjChannel(key), 0, 3);
            const float v = ch == 0 ? ColourMath::Luma709(c[0], c[1], c[2]) : c[ch - 1];
            std::vector<float>& cv = ch == 0 ? x.curve : x.curveCh[ch - 1];
            sOp.hx = std::clamp(v, 0.0f, 1.0f);
            sOp.hy = CurveAt(cv, sOp.hx);
         }
         else if (x.adjType == Scene2DNode::kAdjWhiteBalance)
         {
            if ((int)x.adjP.size() < Scene2DNode::AdjParamCount(Scene2DNode::kAdjWhiteBalance))
               x.adjP = Scene2DNode::AdjParamDefault(Scene2DNode::kAdjWhiteBalance);
            float disp[3] = { c[0], c[1], c[2] };
            if (doc->Doc().linear)
               for (float& v : disp)
                  v = ColorSpace::LinearToSrgb(v);
            Scene2DNode::WhiteBalanceFromPick(disp, std::clamp(x.adjAmt, 0.0f, 1.0f), x.adjP[0], x.adjP[1]);
            Touch();
            sAdjPick = AdjPick();
            sOp = Op();
         }
         else
            sOp.hy = x.adjAmt;
      }))
      {
         sAdjPick = AdjPick();
         sOp = Op();
      }
      else
         sOp.guideIndex = key;
   }
   else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
   {
      // Tools that work on what is under the cursor pick that layer first (the matrix's target rule). The brush,
      // gradient, clone and shape tools keep the active layer: they add, they do not edit what is there.
      // Click tools find the layer under the click. Stroke tools (brush, retouch) stay on the active layer, as in
      // Photoshop, where only Move auto-selects: a blur stroke that starts beside a word must not jump to the page.
      // Color Range's eyedropper takes the click before any tool.
      const bool rangePick = !(inRulerTop || inRulerLeft) && RangeClick(doc, sMouseDoc, io.KeyShift, io.KeyAlt);
      const bool targets = sTool == kWand || sTool == kFill || sTool == kEraser || sTool == kFloodErase || sTool == kBgErase ||
                           sTool == kBlemish || sTool == kObjectSel || sTool == kPerspective ||
                           (sTool == kMeshWarp && !NearMeshHandle(doc, mouse));
      if (targets && !rangePick && !(inRulerTop || inRulerLeft) && !io.KeyAlt && !MaskEditing() && !doc->quickMask)
         ToolTargetAt(doc, sMouseDoc);
      if (rangePick)
      {
      }
      else if (inRulerTop || inRulerLeft)
      {
         // A guide pulled from a ruler: the top ruler makes a horizontal one.
         BeginOp(doc, 6, mouse, "Add guide");
         sOp.before.clear();
         d.guidesOn = true;
         sOp.guideAxis = inRulerTop ? 1 : 0;
         std::vector<float>& gs = sOp.guideAxis == 0 ? d.guidesX : d.guidesY;
         gs.push_back(sOp.guideAxis == 0 ? sMouseDoc.x : sMouseDoc.y);
         sOp.guideIndex = (int)gs.size() - 1;
         Touch();
      }
      else if (sTool == kZoom)
      {
         // A click zooms a step; a drag zooms smoothly about where it began (right in, left out).
         sOp = Op();
         sOp.kind = 19;
         sOp.start = mouse;
         sOp.zoom0 = sZoom;
         sOp.pan0 = sPan;
      }
      else if ((sTool == kClone || sTool == kHeal) && io.KeyAlt)
      {
         sCloneSrc = sMouseDoc;
         sHaveCloneSrc = true;
         sCloneDocUid = sDocUid;
         sCloneLayer = sSel.empty() ? 0 : sSel.back();
         sCloneOffsetSet = false;
         // The Sample setting stays as picked: Current layer copies that layer even where it is empty, so the
         // preview, the live stroke, the commit and undo all read the same source (Photoshop).
      }
      else if (sTool == kPick || ((sTool == kBrush || sTool == kFill) && io.KeyAlt))
      {
         // The eyedropper; Alt with the brush or bucket picks too. Alt on the eyedropper sets the background.
         sOp = Op();
         sOp.kind = 11;
         sOp.selOp = sTool == kPick && io.KeyAlt ? 1 : 0;
      }
      else if (sTool == kUndoBrush && io.KeyAlt)
      {
         // Alt-click: the layer as it is now becomes what the undo brush paints back to.
         if (Layer* al = Active(doc))
            doc->SetUndoSource(al->id);
      }
      else if (BrushTool(sTool))
         BeginStroke(doc, sMouseDoc, io.KeyShift && !RetouchTool(sTool));
      else if (sTool == kFloodErase || sTool == kBlemish)
      {
         if (!PaintRefused(doc))
         {
            LivePixelCopy(doc);
            Layer* al = Active(doc);
            if (al != nullptr && al->kind == Kind::Paint)
            {
               PushUndoCheckpoint(sTool == kBlemish ? "Blemish removal" : "Flood erase");
               if (sTool == kBlemish)
                  doc->Blemish(al->id, sMouseDoc.x, sMouseDoc.y, sBlemishSize * 0.5f);
               else
                  doc->FloodErase(al->id, sMouseDoc.x, sMouseDoc.y, sTolerance, sContiguous, sAllLayers);
               Touch();
            }
         }
      }
      else if (sTool == kStylePick)
      {
         // The first click holds a layer's style; each later click gives it to the layer clicked. Alt picks again.
         const int hit = HitLayer(doc, sMouseDoc);
         if (hit != 0 && (sStyleFrom == 0 || io.KeyAlt || doc->FindLayer(sStyleFrom) == nullptr))
            sStyleFrom = hit;
         else if (hit != 0 && hit != sStyleFrom)
         {
            PushUndoCheckpoint("Paste style");
            doc->CopyLayerStyle(sStyleFrom, hit, sStyleParts);
            Touch();
         }
      }
      else if ((sTool == kPatch || sTool == kCAMove) && !doc->HasSelection())
      {
         // Patch with nothing selected draws the area to mend freehand first (Photoshop's and Affinity's patch
         // tool); the next drag moves it onto clean pixels.
         sOp = Op();
         sOp.kind = 10;
         sOp.selOp = SelOpFor(io);
         sOp.path = { sMouseDoc.x, sMouseDoc.y };
         sOp.start = mouse;
      }
      else if (sTool == kObjectSel || sTool == kPatch || sTool == kCAMove || sTool == kMeasure)
      {
         if (sCam.doc == doc)
            CamEnd(true);   // a new drag lands the held one first
         sOp = Op();
         sOp.kind = sTool == kObjectSel ? 24 : (sTool == kPatch || sTool == kCAMove) ? 25 : 26;
         sOp.docStart = sMouseDoc;
         sOp.start = mouse;
         sOp.selOp = SelOpFor(io);
      }
      else if (sTool == kMeshWarp)
         MeshPress(doc, mouse);
      else if (sTool == kPerspective)
      {
         // A corner of the active layer pulled on its own: the card takes the perspective.
         Layer* al = Active(doc);
         float c[8];
         if (al != nullptr && CanWarp(doc) && doc->Corners(*al, c))
         {
            int best = -1;
            float bd = 12.0f;
            for (int k = 0; k < 4; k++)
            {
               const ImVec2 q = ToScreen(doc, c[k * 2], c[k * 2 + 1]);
               const float dd = std::hypot(q.x - mouse.x, q.y - mouse.y);
               if (dd < bd) { bd = dd; best = k; }
            }
            if (best >= 0)
            {
               BeginOp(doc, 18, mouse, "Perspective");
               sOp.warpHandle = best * 2;   // corner -> handle (TL 0, TR 2, BR 4, BL 6)
               sOp.perspective = false;
               sOp.docStart = ToDoc(doc, mouse);
            }
         }
      }
      else if (sTool == kFill)
         FillAt(doc, sMouseDoc);
      else if (sTool == kGradient)
      {
         sOp = Op();
         sOp.kind = 8;
         sOp.docStart = sMouseDoc;
      }
      else if (sTool == kMarquee)
      {
         sOp = Op();
         sOp.kind = 9;
         sOp.docStart = sMouseDoc;
         sOp.start = mouse;
         sOp.selOp = SelOpFor(io);
         // New, pressed inside the selection: the drag moves the outline only (Photoshop).
         if (sOp.selOp == Scene2DNode::kSelNew && doc->SelectionAt((int)std::floor(sMouseDoc.x), (int)std::floor(sMouseDoc.y)) > 0.0f)
            sOp.kind = 31;
      }
      else if (sTool == kLasso && sLassoKind == 1)
      {
         // Polygon: each click adds a corner; a click on the first, a double-click or Enter closes it.
         if (sPoly.empty())
            sPolyOp = SelOpFor(io);
         const ImVec2 first = sPoly.empty() ? mouse : ToScreen(doc, sPoly[0], sPoly[1]);
         const bool closing = sPoly.size() >= tok::view2d_closing_limit && (std::hypot(mouse.x - first.x, mouse.y - first.y) < tok::view2d_closing_limit_lg ||
                                                    ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
         if (closing)
            ClosePoly(doc);
         else
         {
            sPoly.push_back(sMouseDoc.x);
            sPoly.push_back(sMouseDoc.y);
         }
      }
      else if (sTool == kLasso)
      {
         sOp = Op();
         sOp.kind = 10;
         sOp.selOp = SelOpFor(io);
         sOp.path = { sMouseDoc.x, sMouseDoc.y };
         sOp.start = mouse;
      }
      else if (sTool == kWand)
      {
         Layer* al = Active(doc);
         SelStep("Magic wand");
         doc->SelectWand(sMouseDoc.x, sMouseDoc.y, sTolerance, sContiguous, SelOpFor(io), sAllLayers, al != nullptr ? al->id : 0);
      }
      else if (sTool == kCrop)
      {
         const int h = HoverCropHandle(doc, mouse);
         sOp = Op();
         sOp.start = mouse;
         sOp.docStart = sMouseDoc;
         std::copy(sCrop, sCrop + 4, sOp.crop0);
         std::copy(sCrop, sCrop + 4, sOp.cropWas);
         std::copy(std::begin(sCropQuad), std::end(sCropQuad), sOp.quadWas);
         if (sCropPersp)
         {
            // Perspective: corners and the quad drag; a press elsewhere does nothing.
            if (h >= 0)
            {
               sOp.kind = 5;
               sOp.cropHandle = h;
            }
         }
         else if (sCropStraighten)
         {
            sOp.kind = 5;
            sOp.cropHandle = kCropStraightenDrag;
         }
         else if (h >= 0)
         {
            sOp.kind = 5;
            sOp.cropHandle = h;
         }
         else
         {
            // A fresh box from where the drag starts, level.
            sCropAngle = 0.0f;
            sOp.kind = 5;
            sOp.cropHandle = 4;
            sOp.crop0[0] = sOp.crop0[2] = std::round(sMouseDoc.x);
            sOp.crop0[1] = sOp.crop0[3] = std::round(sMouseDoc.y);
         }
      }
      else if (sTool == kShape)
      {
         Layer* al = Active(doc);
         std::vector<Shape>* items = Items(al);
         int anchor = -1, part = 0;
         const int hit = items != nullptr ? HitItem(doc, *al, *items, mouse, anchor, part) : -1;
         if (hit >= 0 && (part == 3 || io.KeyAlt))
            NodeClick(doc, mouse);
         else
         {
            sOp = Op();
            sOp.kind = 12;
            sOp.start = mouse;
            sOp.docStart = sMouseDoc;
         }
      }
      else if (sTool == kPen)
         PenClick(doc, mouse);
      else if (sTool == kNode)
         NodeClick(doc, mouse);
      else if (sTool == kText)
         TextClick(doc, mouse);
      else if (sTool == kMove)
      {
         // Skew / Distort / Perspective pull the corners (one layer; a group or several layers keep scale and turn).
         const int fm = FreeTransformOn(doc) ? sFreeMode : kFreeAny;
         const bool pullMode = fm == kFreeSkew || fm == kFreeDistort || fm == kFreePerspective;
         if (sGizmoHot >= 0)
         {
            BeginOp(doc, 16, mouse, sGizmoMode == 0 ? "Move layer" : sGizmoMode == 1 ? "Rotate layer" : "Scale layer");
            sOp.gizmoAxis = sGizmoHot;
         }
         else if (groupT && hoverHandle >= 0)
         {
            BeginOp(doc, hoverHandle < 8 ? 20 : 21, mouse, hoverHandle < 8 ? "Scale layers" : "Rotate layers");
            SelBounds(doc, sOp.g0, sOp.g0 + 2);
            if (hoverHandle < 8)
            {
               sOp.hx = kHandleAt[hoverHandle][0];
               sOp.hy = kHandleAt[hoverHandle][1];
               sOp.fromCentre = io.KeyAlt;
            }
         }
         else if (hoverHandle >= 0 && hoverHandle < 8 && ((io.KeyCtrl || io.KeySuper) || pullMode) && CanWarp(doc))
         {
            // Cmd/Ctrl: a corner distorts (with Alt+Shift, perspective), an edge skews. The modes say it instead.
            const bool corner = hoverHandle % 2 == 0;
            BeginOp(doc, 18, mouse, corner ? "Distort layer" : "Skew layer");
            sOp.warpHandle = hoverHandle;
            sOp.perspective = corner && (fm == kFreePerspective || (fm == kFreeAny && io.KeyAlt && io.KeyShift));
            sOp.warpStyle = fm == kFreeSkew && corner ? 1 : fm == kFreeDistort && !corner ? 2 : 0;
            sOp.docStart = ToDoc(doc, mouse);
         }
         else if (hoverHandle >= 0 && hoverHandle < 8)
         {
            BeginOp(doc, 2, mouse, "Scale layer");
            sOp.hx = kHandleAt[hoverHandle][0];
            sOp.hy = kHandleAt[hoverHandle][1];
            sOp.fromCentre = io.KeyAlt;
         }
         else if (hoverHandle == 8)
            BeginOp(doc, 3, mouse, "Rotate layer");
         else if (hoverGuide >= 0)
         {
            BeginOp(doc, 6, mouse, "Move guide");
            sOp.guideAxis = guideAxis;
            sOp.guideIndex = hoverGuide;
            sGuideSel = hoverGuide;
            sGuideSelAxis = guideAxis;
         }
         else if (!(io.KeyCtrl || io.KeySuper) && !FreeTransformOn(doc) && doc->HasSelection() &&
                  doc->SelectionAt((int)std::floor(sMouseDoc.x), (int)std::floor(sMouseDoc.y)) > 0.0f && CanLift(doc))
         {
            // Inside the marquee: the selected pixels move, a hole is left (Photoshop's Move with a selection).
            const size_t undo0 = gUndoStack.size();
            PushUndoCheckpoint("Move selection");
            if (LiftSelection(doc))
               BeginOp(doc, 1, mouse, nullptr);
            else
               RollbackUndoTo(undo0);
         }
         else
         {
            int hit = sAutoSelect || io.KeyCtrl || io.KeySuper ? HitLayer(doc, sMouseDoc) : 0;
            // A click picks the outermost group the layer sits in (Photoshop's Auto-Select Group, Figma);
            // Cmd/Ctrl-click reaches the layer itself.
            if (!(io.KeyCtrl || io.KeySuper))
               hit = OuterGroup(doc, hit);
            if (hit != 0)
            {
               // A layer inside a picked group moves the group (Photoshop's Auto-Select Group).
               bool inPicked = false;
               for (int id : sSel)
                  if (id != hit && doc->IsInside(hit, id))
                     inPicked = true;
               if (inPicked && !io.KeyShift)
                  ;
               else if (io.KeyShift)
                  ToggleSel(hit);
               else if (!Selected(hit))
                  SelectOnly(hit);
               else
               {
                  // Clicking a layer already picked keeps the rest; it becomes the active one.
                  sSel.erase(std::find(sSel.begin(), sSel.end(), hit));
                  sSel.push_back(hit);
               }
            }
            else if (!io.KeyShift)
               sSel.clear();
            if (hit == 0)
            {
               // With no layers to select, dragging moves the canvas; otherwise dragging empty canvas rubber-bands.
               if (doc->Layers().empty())
                  BeginOp(doc, 4, mouse, nullptr);
               else
               {
                  BeginOp(doc, 17, mouse, nullptr);
                  sOp.docStart = sMouseDoc;
                  sOp.selOp = io.KeyShift ? 1 : 0;
                  sOp.before.clear();
               }
            }
            else if (!sSel.empty())
               BeginOp(doc, 1, mouse, "Move layer");
         }
      }
   }
   if (sOp.kind != 0)
   {
      const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left) || (sOp.kind == 4 && ImGui::IsMouseDown(ImGuiMouseButton_Middle));
      if (sOp.kind == 1)
         MoveSelection(doc, mouse);
      else if (sOp.kind == 2)
         ScaleActive(doc, mouse);
      else if (sOp.kind == 3)
         RotateActive(doc, mouse);
      else if (sOp.kind == 20)
         ScaleGroup(doc, mouse);
      else if (sOp.kind == 21)
         RotateGroup(doc, mouse);
      else if (sOp.kind == 16)
         DragGizmo3D(doc, mouse);
      else if (sOp.kind == 18)
         WarpActive(doc, mouse);
      else if (sOp.kind == 27)
         MeshDrag(doc);
      else if (sOp.kind == 31)
         DragOutline(doc, mouse);
      else if (sOp.kind == 26)
      {
         sMeasureA = sOp.docStart;
         sMeasureB = sMouseDoc;
         sMeasureOn = true;
      }
      else if (sOp.kind == 4)
         sPan = ImVec2(sOp.pan0.x + mouse.x - sOp.start.x, sOp.pan0.y + mouse.y - sOp.start.y);
      else if (sOp.kind == 28)
      {
         BrushEngine::Brush& b = ToolBrush();
         b.size = std::clamp(sOp.hx + (mouse.x - sOp.start.x) * tok::view2d_canvas_v / std::max(tok::view2d_canvas_min, sZoom), 1.0f, tok::view2d_canvas_hi);
         b.hardness = std::clamp(sOp.hy - (mouse.y - sOp.start.y) * tok::view2d_hardness_v, 0.0f, 1.0f);
      }
      else if (sOp.kind == 22)
      {
         const ImVec2 vc((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f);
         const float turn = std::atan2(mouse.y - vc.y, mouse.x - vc.x) - std::atan2(sOp.start.y - vc.y, sOp.start.x - vc.x);
         sViewAngle = sOp.angle0;
         sPan = sOp.pan0;
         TurnViewAbout(doc, SnapViewAngle(sOp.angle0 + turn) - sOp.angle0, vc);
      }
      else if (sOp.kind == 5)
         DragCrop(doc, mouse);
      else if (sOp.kind == 19)
      {
         if (std::fabs(mouse.x - sOp.start.x) >= tok::view2d_canvas_limit_sm)
         {
            sZoom = sOp.zoom0;
            sPan = sOp.pan0;
            ZoomAt(doc, std::exp((mouse.x - sOp.start.x) * tok::view2d_exp_reach), sOp.start);
         }
      }
      else if (sOp.kind == 32)
      {
         const float r = sRefineBrushSize * 0.5f, gap = std::max(1.0f, r * 0.5f);
         const float dx = sMouseDoc.x - sRefineLast.x, dy = sMouseDoc.y - sRefineLast.y, len = std::hypot(dx, dy);
         for (int k = 1; (float)k * gap <= len; k++)
         {
            const float t = (float)k * gap / len;
            doc->LiveRefineDab(sRefineLast.x + dx * t, sRefineLast.y + dy * t, r, io.KeyAlt);
         }
         if (len >= gap)
            sRefineLast = ImVec2(sRefineLast.x + dx * (std::floor(len / gap) * gap / len), sRefineLast.y + dy * (std::floor(len / gap) * gap / len));
      }
      else if (sOp.kind == 30)
      {
         if (!sRemoveQueue.empty())
            sRemoveQueue.back().Add(sMouseDoc.x, sMouseDoc.y);
      }
      else if (sOp.kind == 29)
      {
         const float r = sSelBrush.size * 0.5f, gap = std::max(1.0f, r * 0.5f);
         const float dx = sMouseDoc.x - sQuickLast.x, dy = sMouseDoc.y - sQuickLast.y, len = std::hypot(dx, dy);
         for (int k = 1; (float)k * gap <= len; k++)
         {
            const float t = (float)k * gap / len;
            doc->QuickSelectDab(sQuickLast.x + dx * t, sQuickLast.y + dy * t, r, ImGui::GetIO().KeyAlt != sSelBrushSub);
         }
         if (len >= gap)
            sQuickLast = ImVec2(sQuickLast.x + dx * (std::floor(len / gap) * gap / len), sQuickLast.y + dy * (std::floor(len / gap) * gap / len));
      }
      else if (sOp.kind == 7)
      {
         if (sSurfaceStroke)
            doc->SurfacePaintTo(sMouseDoc.x, sMouseDoc.y, PenNow());
         else
         {
            if (sTool == kBrush)
               doc->PaintFollow(sBrush);
            const float pen = PenNow(doc);
            if (sOp.snapStage <= 0)
               doc->PaintTo(sMouseDoc.x, sMouseDoc.y, pen);
            ShapeSnapTrack(doc);
            doc->PaintTick(ImGui::GetIO().DeltaTime);
            if (!sGroupStrokeIds.empty())
               sGroupStrokePts.push_back({ sMouseDoc.x, sMouseDoc.y, pen });
            NotePenSample(sMouseDoc);
         }
      }
      else if (sOp.kind == 10)
      {
         const ImVec2 last = ToScreen(doc, sOp.path[sOp.path.size() - 2], sOp.path.back());
         if (std::hypot(mouse.x - last.x, mouse.y - last.y) >= tok::view2d_canvas_limit_xs)
         {
            sOp.path.push_back(sMouseDoc.x);
            sOp.path.push_back(sMouseDoc.y);
         }
      }
      else if (sOp.kind == 12)
         DragShape(doc, mouse);
      else if (sOp.kind == 13)
         PenDrag(doc, mouse);
      else if (sOp.kind == 14)
         NodeDrag(doc);
      else if (sOp.kind == 23)
      {
         const float dx = (mouse.x - sOp.start.x) / tok::view2d_dx_ratio, dy = (sOp.start.y - mouse.y) / tok::view2d_dy_ratio;
         WithAdjKey(doc, sOp.guideIndex, [&](auto& x)
         {
            if (x.adjType == Scene2DNode::kAdjCurves)
            {
               const int ch = std::clamp(AdjChannel(sOp.guideIndex), 0, 3);
               std::vector<float>& cv = ch == 0 ? x.curve : x.curveCh[ch - 1];
               const int i = CurvePointAt(cv, sOp.hx);
               if (i >= 0)
                  cv[(size_t)i * 2 + 1] = std::clamp(sOp.hy + dy, 0.0f, 1.0f);
            }
            else
            {
               float lo = 0.0f, hi = 1.0f;
               Scene2DNode::AdjRange(x.adjType, lo, hi);
               x.adjAmt = std::clamp(sOp.hy + dx * (hi - lo), lo, hi);
            }
         });
         Touch();
      }
      else if (sOp.kind == 11)
      {
         // On a painted 3D surface the eyedropper reads the paint, not the lit picture.
         float c[4];
         Layer* a = Active(doc);
         if (a != nullptr && sSurfacePaint && a->HasSkin() && doc->SurfaceColor(a->id, sMouseDoc.x, sMouseDoc.y, c))
            std::copy(c, c + 3, sOp.selOp == 1 ? sBg : sFg);
         else
            doc->Pick(sMouseDoc.x, sMouseDoc.y, sOp.selOp == 1 ? sBg : sFg, sPickSize,
                      sPickLayer && a != nullptr && a->kind == Kind::Paint ? a->id : 0, sZoom);
      }
      else if (sOp.kind == 6)
      {
         std::vector<float>& gs = sOp.guideAxis == 0 ? d.guidesX : d.guidesY;
         if (sOp.guideIndex >= 0 && sOp.guideIndex < (int)gs.size())
            gs[sOp.guideIndex] = std::round(sOp.guideAxis == 0 ? sMouseDoc.x : sMouseDoc.y);
         Touch();
      }
      if (!held)
      {
         if (sOp.kind == 7)
            EndStroke(doc);
         else if (sOp.kind == 29)
         {
            doc->QuickSelectEnd(sSelBrushEnhance ? params::view2d::enhance_radius : 0.0f, params::view2d::enhance_smooth);
            Touch();
         }
         else if (sOp.kind == 30 && sRemoveEach)
            RunRemove(doc);
         else if (sOp.kind == 32)
         {
            LivePreview(doc);   // the brush's edge shows once the stroke ends
            Touch();
         }
         else if (sOp.kind == 19 && std::fabs(mouse.x - sOp.start.x) < tok::view2d_canvas_limit_sm)
            ZoomAt(doc, io.KeyAlt ? 0.5f : tok::view2d_zoom_at_ratio, mouse);
         else if (sOp.kind == 5 && sOp.cropHandle == kCropStraightenDrag)
         {
            if (std::hypot(sMouseDoc.x - sOp.docStart.x, sMouseDoc.y - sOp.docStart.y) >= tok::view2d_canvas_limit_sm)
               sCropAngle = StraightenAngle(sOp.docStart.x, sOp.docStart.y, sMouseDoc.x, sMouseDoc.y);
            sCropStraighten = false;
         }
         else if (sOp.kind == 5 && !CropBoxOk())
         {
            // A click without a drag keeps the box there was; a quad dragged inside out springs back.
            std::copy(sOp.cropWas, sOp.cropWas + 4, sCrop);
            std::copy(std::begin(sOp.quadWas), std::end(sOp.quadWas), sCropQuad);
         }
         else if (sOp.kind == 12 && sOp.made && sShapePathMode)
            ShapeItemToWorkPath(doc);
         else if (sOp.kind == 13)
         {
            Layer* pl = Active(doc);
            std::vector<Shape>* items = Items(pl);
            if (items != nullptr && sPenItem >= 0 && sPenItem < (int)items->size() && (*items)[sPenItem].closed)
               sPenItem = -1;
         }
         else if (sOp.kind == 17)
            MarqueeLayers(doc, sOp.docStart, sMouseDoc, true);   // the press already cleared it unless Shift
         else if (sOp.kind == 24)
         {
            // With the "select" pack a click takes the object under it and a drag the thing in the box (SAM);
            // without it the classic box tool, which needs a drag.
            const bool dragged = std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) >= tok::view2d_canvas_limit_sm;
            Layer* al = Active(doc);
            const int layerId = al != nullptr ? al->id : 0;
            const float ex = dragged ? sMouseDoc.x : sOp.docStart.x, ey = dragged ? sMouseDoc.y : sOp.docStart.y;
            int ai = 0;
            if (dragged || AiSelect::Available())
            {
               SelStep("Object selection");
               ai = doc->SelectObjectAi(sOp.docStart.x, sOp.docStart.y, ex, ey, sOp.selOp, sAllLayers, layerId);
               if (ai == 0 && dragged)
                  doc->SelectObject(sOp.docStart.x, sOp.docStart.y, sMouseDoc.x, sMouseDoc.y, sOp.selOp, sAllLayers, layerId);
            }
            else
            {
               // No pack and a click: the shape (or colour patch) under it.
               SelStep("Object selection");
               ai = doc->SelectObjectPoint(sOp.docStart.x, sOp.docStart.y, sOp.selOp, sAllLayers, layerId) ? 1 : 0;
            }
            sObjSoftPending = sObjSoft && ai == 2;
            if (sObjSoft && ai != 2 && (ai == 1 || dragged))
               doc->ModifySelection(4, 2);
         }
         else if (sOp.kind == 25 && doc->HasSelection() && std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) >= tok::view2d_canvas_limit_sm &&
                  !PaintRefused(doc))
         {
            // The selection is mended from where it was dragged to.
            LivePixelCopy(doc);
            Layer* al = Active(doc);
            const float cdx = sMouseDoc.x - sOp.docStart.x, cdy = sMouseDoc.y - sOp.docStart.y;
            if (sTool == kCAMove && sCamTransform)
            {
               // Transform On Drop: held, with a preview, until Enter.
               CamDropPreview();
               sCam.doc = doc;
               sCam.p = CamParamsNow(cdx, cdy);
            }
            else if (sTool == kCAMove)
               CamApply(doc, CamParamsNow(cdx, cdy));
            else if (sPatchCa)
            {
               // Content-aware patch: mended from the content there, or (selection is source) its content
               // copied there.
               Scene2DNode::CamParams p = CamParamsNow(cdx, cdy);
               p.extend = true;
               p.sampleAll = false;
               p.patch = !sPatchSrc;
               CamApply(doc, p);   // selection is source: the selection goes with the copy
            }
            else if (al != nullptr && al->kind == Kind::Paint)
            {
               PushUndoCheckpoint("Patch selection");
               const float pdx = sMouseDoc.x - sOp.docStart.x, pdy = sMouseDoc.y - sOp.docStart.y;
               PatchApply(doc, al->id, pdx, pdy);
               Touch();
            }
         }
         else if (sOp.kind == 27)
            MeshRelease(doc);
         else if (sOp.kind == 15)
            TextRelease(doc, mouse);
         else if (sOp.kind == 8 && std::hypot(mouse.x - ToScreen(doc, sOp.docStart.x, sOp.docStart.y).x,
                                              mouse.y - ToScreen(doc, sOp.docStart.x, sOp.docStart.y).y) > tok::view2d_canvas_limit_xs)
            GradientTo(doc, sOp.docStart, sMouseDoc);
         else if (sOp.kind == 31 && !sOp.made)
         {
            SelStep("Deselect");   // a click inside it without a drag drops it, as outside
            doc->Deselect();
         }
         else if (sOp.kind == 9)
         {
            // A click without a drag drops the selection, as in every image editor.
            if (std::hypot(mouse.x - sOp.start.x, mouse.y - sOp.start.y) < tok::view2d_canvas_limit_sm)
            {
               if (sOp.selOp == Scene2DNode::kSelNew && doc->HasSelection())
               {
                  SelStep("Deselect");
                  doc->Deselect();
               }
            }
            else
            {
               const ImVec2 e = MarqueeEnd(sOp.docStart, sMouseDoc), s0 = MarqueeStart(sOp.docStart, e);
               SelStep("Marquee");
               doc->SelectRect(s0.x, s0.y, e.x, e.y, sOp.selOp, sFeather, sMarqueeShape == 1, sMarqueeAA);
               TargetSelection(doc);
            }
         }
         else if (sOp.kind == 10)
         {
            if (sOp.path.size() >= tok::view2d_canvas_limit_sm_i)
            {
               SelStep("Lasso");
               doc->SelectPolygon(sOp.path, sOp.selOp, sFeather, true);
               TargetSelection(doc);
            }
            else if (sOp.selOp == Scene2DNode::kSelNew && doc->HasSelection())
            {
               SelStep("Deselect");
               doc->Deselect();
            }
         }
         // A guide let go over its ruler goes away.
         if (sOp.kind == 6 && ((sOp.guideAxis == 1 && mouse.y < sViewMn.y) || (sOp.guideAxis == 0 && mouse.x < sViewMn.x)))
         {
            std::vector<float>& gs = sOp.guideAxis == 0 ? d.guidesX : d.guidesY;
            if (sOp.guideIndex >= 0 && sOp.guideIndex < (int)gs.size())
               gs.erase(gs.begin() + sOp.guideIndex);
            Touch();
         }
         sOp = Op();
         sSnapX.clear();
         sSnapY.clear();
      }
   }
   dl->PopClipRect();
   if (sTextEdit != 0)
      DrawTextEditor(doc);
   DrawRasterAsk(doc);
   DrawFillDialog(doc);
   DrawTraceDialog(doc);
}

   // ui-content-end

void BarDivider()
{
   const float top = ImGui::GetItemRectMin().y;
   if (sBarCutting)
      sBarCuts.push_back(ImGui::GetItemRectMax().x - sBarCutX0);
   FormParts::Inline(0.0f, tok::space_2);
   const ImVec2 p = ImGui::GetCursorScreenPos();
   const float x = std::round(p.x) + tok::px_align;
   ImGui::GetWindowDrawList()->AddLine(ImVec2(x, top + tok::space_1_5), ImVec2(x, top + sRowH - tok::space_1_5), ImGui::GetColorU32(ImGuiCol_Separator), tok::view2d_bar_divider_stroke);
   ImGui::SetCursorScreenPos(ImVec2(p.x, top));
   Ui::Claim(ImVec2(tok::view2d_spacer_w, sRowH));
   FormParts::Inline(0.0f, tok::space_2);
}
} // namespace app::v2d
