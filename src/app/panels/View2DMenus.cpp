// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.
#include "app/panels/View2DInternal.h"

namespace app::v2d
{
// ---- deferred actions -------------------------------------------------

void DeleteDoc(Scene2DNode* doc)
{
   PushUndoCheckpoint("Delete document");
   std::vector<int> nodes;
   for (GraphNode& gn : gNodes)
      if (auto* out = dynamic_cast<OutputNode*>(gn.node.get()))
         if (doc->panelOnly && out->Input().GetSource() == doc)
            nodes.push_back(gn.index);
   if (const GraphNode* self = DocGraphNode())
      nodes.push_back(self->index);
   sDocUid = 0;
   sSel.clear();
   for (int index : nodes)
      RemoveNodeByIndex(index);
}

// A paint layer becomes a Draw node fed by the pixels (saved as a PNG next

// to the patch), and the layer then shows that node.

void ConvertToDraw(Scene2DNode* doc, int id)
{
   std::vector<uint8_t> rgba;
   int w = 0, h = 0;
   if (!doc->ReadPaint(id, rgba, w, h) || w <= 0 || h <= 0)
      return;
   // ReadPaint gives rows bottom first; files are top first.
   std::vector<uint8_t> flipped(rgba.size());
   for (int y = 0; y < h; y++)
      std::memcpy(&flipped[(size_t)y * w * 4], &rgba[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);
   namespace fs = std::filesystem;
   fs::path dir = gPatchPath.empty() ? fs::path(AppPaths::AppSupportDir()) / "Paint" : fs::path(gPatchPath).parent_path();
   std::error_code ec;
   fs::create_directories(dir, ec);
   const std::string stem = gPatchPath.empty() ? std::string("paint") : fs::path(gPatchPath).stem().string();
   fs::path file;
   for (int n = 1; n < 10000; n++)
   {
      file = dir / (stem + "-layer" + std::to_string(id) + (n > 1 ? "-" + std::to_string(n) : std::string()) + ".png");
      if (!fs::exists(file, ec))
         break;
   }
   if (stbi_write_png(file.string().c_str(), w, h, 4, flipped.data(), w * 4) == 0)
      return;
   PushUndoCheckpoint("Convert to Draw node");
   GraphNode* self = DocGraphNode();
   const ImVec2 at = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
   GraphNode* img = SpawnNode("Image Source", "Source", at.x - 760.0f, at.y);
   if (img == nullptr)
      return;
   const int imgIndex = img->index;
   if (auto* src = dynamic_cast<ImageSourceNode*>(img->node.get()))
      src->Load(file.string());
   GraphNode* draw = SpawnNode("Draw", "Source", at.x - 380.0f, at.y);
   if (draw == nullptr)
      return;
   std::string err;
   ConnectNodes(imgIndex, 0, draw->index, 0, err);
   const uint64_t drawUid = draw->uid;
   if (Layer* l = doc->FindLayer(id))
   {
      // The picture keeps its place: a Fit-none node layer is placed by the same box.
      l->kind = Kind::Node;
      l->uid = drawUid;
      l->fit = Scene2DNode::kFitNone;
      l->tiles.clear();
      l->pw = l->ph = 0;
      doc->Commit();
   }
   gPatchDirty = true;
}

// The vector layer becomes a Sketch node drawing the same picture as SVG; the

// layer keeps its place and points at the node.

void ConvertToSketch(Scene2DNode* doc, int id)
{
   Layer* l = doc->FindLayer(id);
   if (l == nullptr)
      return;
   float bw = 1, bh = 1;
   doc->LayerBox(*l, bw, bh);
   const std::string svg = doc->ToSvg(*l);
   PushUndoCheckpoint("Convert to Sketch node");
   GraphNode* self = DocGraphNode();
   const ImVec2 at = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
   GraphNode* gn = SpawnNode("Sketch", "Source", at.x - 380.0f, at.y);
   if (gn == nullptr)
      return;
   if (auto* sk = dynamic_cast<SketchNode*>(gn->node.get()))
   {
      sk->svg = svg;
      sk->svgName = LayerName(*l) + ".svg";
      sk->width = bw;
      sk->height = bh;
      sk->code = "// Drawn from a 2D View vector layer. Animate parts with svgSet(\"#id\", \"attr\", value).\n"
                 "function draw(t) {\n  svgDraw(0, 0, width, height);\n}\n";
      sk->Apply();
   }
   const uint64_t uid = gn->uid;
   if ((l = doc->FindLayer(id)) != nullptr)
   {
      l->kind = Kind::Node;
      l->uid = uid;
      l->fit = Scene2DNode::kFitNone;
      l->shapes.clear();
      l->pw = l->ph = 0;
      doc->Commit();
   }
   gPatchDirty = true;
}

// The text layer becomes a Text node set the same way.

void ConvertToTextNode(Scene2DNode* doc, int id)
{
   Layer* l = doc->FindLayer(id);
   if (l == nullptr)
      return;
   float bw = 1, bh = 1;
   doc->LayerBox(*l, bw, bh);
   PushUndoCheckpoint("Convert to Text node");
   GraphNode* self = DocGraphNode();
   const ImVec2 at = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
   GraphNode* gn = SpawnNode("Text", "Source", at.x - 380.0f, at.y);
   if (gn == nullptr)
      return;
   if (auto* tn = dynamic_cast<TextNode*>(gn->node.get()))
   {
      tn->text = l->text;
      tn->fontName = l->font;
      tn->fontSize = l->fontSize;
      std::copy(l->textC, l->textC + 3, tn->color);
      tn->tracking = l->tracking;
      tn->align = l->align;
      tn->lineSpacing = l->leading;
      tn->wordWrap = l->boxW > 0.0f;
      tn->wrapWidth = 1.0f;
      tn->wrapHeight = 1.0f;
      tn->fitToBox = false;
      tn->width = bw;
      tn->height = bh;
   }
   const uint64_t uid = gn->uid;
   if ((l = doc->FindLayer(id)) != nullptr)
   {
      // The box keeps its size and place; the text's alpha moves to the layer.
      l->opacity *= std::clamp(l->textC[3], 0.0f, 1.0f);
      l->kind = Kind::Node;
      l->uid = uid;
      l->fit = Scene2DNode::kFitNone;
      doc->Commit();
   }
   gPatchDirty = true;
}

void RunPending(Scene2DNode* doc)
{
   const Pending todo = sPending;
   sPending = Pending();
   GraphNode* self = DocGraphNode();
   const ImVec2 at = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
   switch (todo.what)
   {
   case Pending::NewFromClip:
   {
      // File > New from Clipboard: a document the clipboard picture's size, with the picture as its one layer.
      std::vector<unsigned char> png, rgba;
      int w = 0, h = 0;
      if (std::getenv("INFINITE_VIEW2DTEST") != nullptr || !Platform::ClipboardImage(png, rgba, w, h))
         break;
      if (!png.empty())
      {
         int ch = 0;
         constexpr size_t kPx = params::view2d::kRgba;
         unsigned char* img = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &ch, (int)kPx);
         if (img == nullptr)
            break;
         rgba.assign(img, img + (size_t)w * h * kPx);
         stbi_image_free(img);
      }
      if (w <= 0 || h <= 0 || rgba.size() < (size_t)w * h * params::view2d::kRgba)
         break;
      PushUndoCheckpoint("New from clipboard");
      if (Scene2DNode* nd = MakeDoc(at.x, at.y + tok::view2d_run_pending_span, ""))
      {
         nd->CanvasSize(w, h, 0);
         nd->AddFileLayer(0, "Pasted", 0, 0, w, h, rgba);
         nd->Commit();
         for (GraphNode& gn : gNodes)
            if (gn.node.get() == nd)
               sDocUid = gn.uid;
         sSel.clear();
         sNeedFit = true;
      }
      break;
   }
   case Pending::DupToDoc:
   {
      // Duplicate To: the selected layers (a layer inside a selected group goes with it) into another document,
      // above its active layer, or into a new document of this one's size. One undo step; the destination shows.
      std::vector<int> tops;
      for (int id : sSel)
      {
         bool inner = false;
         for (int o : sSel)
            inner = inner || (o != id && doc->IsInside(id, o));
         if (!inner && doc->FindLayer(id) != nullptr)
            tops.push_back(id);
      }
      if (tops.empty())
         break;
      Scene2DNode* dst = nullptr;
      uint64_t dstUid = 0;
      for (GraphNode& gn : gNodes)
         if (todo.uid != 0 && gn.uid == todo.uid)
         {
            dst = dynamic_cast<Scene2DNode*>(gn.node.get());
            dstUid = gn.uid;
         }
      if (todo.uid != 0 && (dst == nullptr || dst == doc))
         break;
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint("Duplicate layers to document");
      std::vector<int> made;
      std::string err;
      if (dst == nullptr)
      {
         if ((dst = MakeDoc(at.x, at.y + tok::view2d_run_pending_span, "")) != nullptr)
            made = dst->TakeLayersAsNewDocument(*doc, tops, "", "");
      }
      else
      {
         // The panel keeps no selection for a document it is not showing, so the copies go on top there.
         made = dst->CopyLayersFrom(*doc, tops, 0, &err);
         if (!made.empty())
         {
            sDocUid = dstUid;
            sNeedFit = true;
         }
      }
      if (made.empty())
      {
         RollbackUndoTo(undo0);
         if (!err.empty())
            Notices::Post(Notices::Level::Warning, "view2d.dupto", T("Can't duplicate layers"), err);
         break;
      }
      sSel = made;
      Touch();
      break;
   }
   case Pending::RefineDoc:
   {
      PushUndoCheckpoint("Refine to new document");
      if (Scene2DNode* nd = MakeDoc(at.x, at.y + tok::view2d_run_pending_span, ""))
         if (const int id = nd->RefineIntoNewDocument(*doc, todo.arg, todo.uid != 0))
            sSel = { id };
      Touch();
      break;
   }
   case Pending::NewDoc:
      PushUndoCheckpoint("New document");
      MakeDoc(at.x, at.y + tok::view2d_run_pending_span, "");
      break;
   case Pending::DuplicateDoc:
   {
      PushUndoCheckpoint("Duplicate document");
      MakeDoc(at.x, at.y + tok::view2d_run_pending_span, DocTextWithoutSelection(doc->DocText()));
      break;
   }
   case Pending::DeleteDoc: DeleteDoc(doc); break;
   case Pending::OpenFile:
      if (!AuditNoDialog())
         for (const std::string& path : Platform::OpenFilesDialog(T("Open"), { "psd", "ora" }))
            OpenLayeredFile(path, ImVec2(at.x, at.y + tok::view2d_run_pending_span));
      break;
   case Pending::ExportPsd:
   case Pending::ExportOra:
      ExportLayered(doc, todo.what == Pending::ExportOra ? "ora" : "psd");
      break;
   case Pending::Convert:
      if (self != nullptr)
      {
         PushUndoCheckpoint("Convert document to node");
         doc->panelOnly = false;
         doc->Commit();
         self->hiddenFromCanvas = false;
         gRequestSelectNodeIndex = self->index;
         gRequestFitViewNodeIndex = self->index;
      }
      break;
   case Pending::LayerOutput:
      if (Layer* l = Active(doc))
      {
         PushUndoCheckpoint("Layer as output");
         l->output = !l->output;
         // Other nodes read it from the canvas, so the document becomes a node.
         if (l->output && doc->panelOnly && self != nullptr)
         {
            doc->panelOnly = false;
            self->hiddenFromCanvas = false;
            gRequestSelectNodeIndex = self->index;
         }
         doc->Commit();
      }
      break;
   case Pending::LayerBelow:
      if (Layer* l = Active(doc))
      {
         PushUndoCheckpoint("Effect on below");
         l->below = !l->below;
         doc->Commit();
      }
      break;
   case Pending::RenderImage: RenderImage(); break;
   case Pending::RenderAnim: RenderAnimation(doc); break;
   case Pending::Group:
      if (!sSel.empty() && doc->CanGroup(sSel))
      {
         PushUndoCheckpoint("Group layers");
         const int g = doc->GroupLayers(sSel);
         if (Layer* gl = doc->FindLayer(g))
            gl->open = false;   // Group from Layers starts collapsed, as in Photoshop
         doc->Commit();
         SelectOnly(g);
      }
      break;
   case Pending::Ungroup:
      if (Layer* a = Active(doc))
         if (a->kind == Kind::Group)
         {
            PushUndoCheckpoint("Ungroup");
            const std::vector<int> kids = doc->ChildrenOf(a->id);
            doc->Ungroup(a->id);
            sSel = kids;
         }
      break;
   case Pending::FlattenGroup:
      if (Layer* a = Active(doc))
         if (a->kind == Kind::Group)
         {
            static int sFlatGroupFrame = 1 << 25;
            const size_t undo0 = gUndoStack.size();
            PushUndoCheckpoint("Flatten group");
            if (const int nid = doc->MergeLayers({ a->id }, ++sFlatGroupFrame))
               SelectOnly(nid);
            else
               RollbackUndoTo(undo0);
            Touch();
         }
      break;
   case Pending::MergeDown:
   case Pending::MergeVisible:
   case Pending::Flatten:
   {
      // Merge Down: the active layer and the one under it (Merge Layers when more are selected). Merge Visible:
      // every shown top-level layer, hidden ones kept. Flatten: everything, hidden ones dropped. One undo step.
      std::vector<int> ids;
      if (todo.what == Pending::MergeDown)
      {
         if (sSel.size() > 1)
            ids = sSel;
         else if (Layer* a = Active(doc))
            if (const int under = LayerUnder(doc, a->id))
               ids = { under, a->id };
      }
      else
         for (int c : doc->ChildrenOf(0))
            if (const Layer* l = doc->FindLayer(c))
               if (todo.what == Pending::Flatten || doc->Shown(*l))
                  ids.push_back(c);
      if (ids.size() < tok::view2d_run_pending_limit && todo.what != Pending::Flatten)
         break;
      if (ids.empty())
         break;
      static int sMergeFrame = 1 << 24;
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint(todo.what == Pending::Flatten ? "Flatten image" : todo.what == Pending::MergeVisible ? "Merge visible" : "Merge layers");
      if (const int nid = doc->MergeLayers(ids, ++sMergeFrame))
         SelectOnly(nid);
      else
         RollbackUndoTo(undo0);   // a refused merge is no step
      Touch();
      break;
   }
   case Pending::Duplicate:
      if (SelectionActsOnPixels(doc))
      {
         PushUndoCheckpoint("Layer via copy");
         if (const int nid = SelectionToLayer(doc, false))
            SelectOnly(nid);
      }
      else if (sSel.size() > 1)
      {
         // Every selected layer (a layer inside a selected group goes with its group), each copy above its
         // original; copies of a linked set are linked to each other, not to the originals.
         PushUndoCheckpoint("Duplicate layers");
         std::vector<int> tops;
         for (int id : sSel)
         {
            bool inner = false;
            for (int o : sSel)
               inner = inner || (o != id && doc->IsInside(id, o));
            if (!inner && doc->FindLayer(id) != nullptr)
               tops.push_back(id);
         }
         std::vector<std::pair<int, int>> made;
         for (int id : tops)
            if (const int c = doc->Duplicate(id))
               made.push_back({ id, c });
         doc->RelinkCopies(made);
         sSel.clear();
         for (const auto& m : made)
            sSel.push_back(m.second);
         Touch();
      }
      else if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Duplicate layer");
         SelectOnly(doc->Duplicate(a->id));
      }
      break;
   case Pending::LinkLayers:
      LinkSelected(doc);
      break;
   case Pending::SelectLinked:
      SelectLinked(doc);
      break;
   case Pending::Copy:
   case Pending::Cut:
      // The filter mask targeted: its grey is what is copied (never the layer mask); a cut hides the effects there.
      if (Layer* fa = Active(doc); sEditFxMask && fa != nullptr && fa->HasFilterMask() && !doc->quickMask)
      {
         const bool cut = todo.what == Pending::Cut;
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint(cut ? "Cut" : "Copy");
         const int src = fa->id;
         if (const int nid = doc->FilterMaskToLayer(src, src))
         {
            ClipToOs(doc, { nid });
            ClipLayers(doc, { nid });
            sPasteCount = -1;
            doc->RemoveLayer(nid);
            SelectOnly(src);
            if (cut)
               doc->FillFilterMask(src, 0.0f);
         }
         else
            RollbackUndoTo(undo0);
         break;
      }
      // The layer the user picked is the one copied. A new selection already picked the layer it covers; re-targeting
      // here made a leftover selection copy the same top layer's pixels again whatever layer was picked since.
      if (SelectionActsOnPixels(doc))
      {
         const bool cut = todo.what == Pending::Cut;
         PushUndoCheckpoint(cut ? "Cut" : "Copy");
         const int src = Active(doc)->id;
         if (const int nid = SelectionToLayer(doc, cut))
         {
            ClipToOs(doc, { nid });
            ClipLayers(doc, { nid });
            sPasteCount = -1;   // pixels paste in place first, like Affinity and Photoshop
            doc->RemoveLayer(nid);
            SelectOnly(src);
         }
      }
      else if (!sSel.empty())
      {
         // Whole layers: they go on the system clipboard too, or an older picture copied in another app stays
         // there and every Paste brings that picture back instead of these layers.
         ClipToOs(doc, sSel);
         ClipLayers(doc, sSel);
         sPasteCount = 0;
         if (todo.what == Pending::Cut)
            DeleteSelected(doc);
      }
      break;
   case Pending::CopyMerged:
      // Every shown layer as one picture, cut to the selection: a pixel clip that pastes in place (Photoshop).
      if (const int nid = MergedLayer(doc, VisibleTop(doc), true, 0))
      {
         ClipToOs(doc, { nid });
         ClipLayers(doc, { nid });
         sPasteCount = -1;
         doc->RemoveLayer(nid);
         doc->Commit();
      }
      break;
   case Pending::StampVisible:
   case Pending::StampDown:
   {
      // Stamp: the shown layers (or the selected ones) merged into a new layer above the active one; they stay.
      Layer* a = Active(doc);
      const std::vector<int> set = todo.what == Pending::StampVisible ? VisibleTop(doc) : sSel;
      if (set.empty() || a == nullptr)
         break;
      PushUndoCheckpoint(todo.what == Pending::StampVisible ? "Stamp visible" : "Stamp layers");
      if (const int nid = MergedLayer(doc, set, false, a->id))
         SelectOnly(nid);
      Touch();
      break;
   }
   case Pending::Paste:
      if (PasteFromOs(doc))
         break;
      if (!sClip.empty())
      {
         PushUndoCheckpoint("Paste layer");
         Layer* a = Active(doc);
         sPasteCount++;
         const float nudge = tok::view2d_nudge_ratio * std::max(0, sPasteCount);
         sSel = doc->PasteLayers(ClipFor(doc), a != nullptr ? a->id : 0, nudge, nudge);
      }
      break;
   case Pending::Delete: DeleteSelected(doc); break;
   case Pending::AddFill: AddFill(doc); break;
   case Pending::AddAdjust: AddAdjust(doc, todo.arg); break;
   case Pending::AddPaint: AddPaint(doc); break;
   case Pending::AddMask:
      if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Add layer mask");
         doc->AddPixelMask(a->id);
         sEditMask = true;
         sEditFxMask = false;          // like Photoshop: the new mask is what the brush paints
      }
      break;
   case Pending::MaskFromSel:
      if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Mask from selection");
         doc->MaskFromSelection(a->id);
         doc->Deselect();
         sEditMask = true;
         sEditFxMask = false;
      }
      break;
   case Pending::MaskFromAlpha:
      if (Layer* a = Active(doc))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Mask from transparency");
         if (doc->MaskFromTransparency(a->id))
         {
            sEditMask = true;
            sEditFxMask = false;
         }
         else
            RollbackUndoTo(undo0);
      }
      break;
   case Pending::HideSel:
   {
      // Every selected layer without a mask gets one hiding the selection, in one undo step.
      const size_t undo0 = gUndoStack.size();
      PushUndoCheckpoint("Hide selection");
      std::vector<int> ids = sSel;
      if (ids.empty())
         if (Layer* a = Active(doc))
            ids.push_back(a->id);
      bool any = false;
      for (int id : ids)
         any = doc->MaskHideSelection(id) || any;
      if (any)
      {
         doc->Deselect();
         sEditMask = true;
         sEditFxMask = false;
      }
      else
         RollbackUndoTo(undo0);
      break;
   }
   case Pending::MaskObjects:
      if (Layer* a = Active(doc))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Mask all objects");
         if (!doc->MaskAllObjects(a->id))
            RollbackUndoTo(undo0);   // the mask lands later, through AiSelectPoll
      }
      break;
   case Pending::ApplyMask:
      if (Layer* a = Active(doc))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Apply layer mask");
         if (doc->ApplyPixelMask(a->id))
            sEditMask = sEditFxMask = false;
         else
            RollbackUndoTo(undo0);
      }
      break;
   case Pending::AddFxMask:
      if (Layer* a = Active(doc))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Add filter mask");
         if (doc->AddFilterMask(a->id))
         {
            sEditFxMask = true;   // like the layer mask: the new mask is what the brush paints
            sEditMask = false;
         }
         else
            RollbackUndoTo(undo0);
      }
      break;
   case Pending::RemoveFxMask:
      if (Layer* a = Active(doc); a != nullptr && a->HasFilterMask())
      {
         PushUndoCheckpoint("Delete filter mask");
         doc->RemoveFilterMask(a->id);
         sEditFxMask = false;
      }
      break;
   case Pending::BlurFxMask:
      if (Layer* a = Active(doc))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Blur filter mask");
         if (!doc->BlurFilterMask(a->id, sFxMaskBlur))
            RollbackUndoTo(undo0);
      }
      break;
   case Pending::InvertMask:
      if (Layer* a = Active(doc))
      {
         const size_t undo0 = gUndoStack.size();
         PushUndoCheckpoint("Invert mask");
         if (!doc->InvertPixelMask(a->id))
            RollbackUndoTo(undo0);
      }
      break;
   case Pending::RemoveMask:
      if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Delete layer mask");
         doc->RemovePixelMask(a->id);
         sEditMask = sEditFxMask = false;
      }
      break;
   case Pending::ToDraw:
      if (Layer* a = Active(doc))
         if (a->kind == Kind::Paint)
            ConvertToDraw(doc, a->id);
      break;
   case Pending::AddVector:
   {
      PushUndoCheckpoint("New vector layer");
      SelectOnly(PlaceNew(doc, doc->AddVectorLayer(NewAbove(doc))).id);
      sVecTarget = 0;
      if (!VectorTool(sTool))
         sTool = kPen;
      break;
   }
   case Pending::AddVMask:
      if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Add vector mask");
         a->hasVMask = true;
         a->vmaskOn = true;
         sVecTarget = 1;
         sItem = -1;
         if (!VectorTool(sTool))
            sTool = kPen;
         doc->Commit();
      }
      break;
   case Pending::RemoveVMask:
      if (Layer* a = Active(doc))
      {
         PushUndoCheckpoint("Delete vector mask");
         a->hasVMask = false;
         a->vmask.clear();
         sVecTarget = 0;
         sItem = -1;
         doc->Commit();
      }
      break;
   case Pending::ToSketch:
      if (Layer* a = Active(doc))
         if (a->kind == Kind::Vector)
            ConvertToSketch(doc, a->id);
      break;
   case Pending::ToText:
      if (Layer* a = Active(doc))
         if (a->kind == Kind::Text)
            ConvertToTextNode(doc, a->id);
      break;
   case Pending::ToShapes:
      if (Layer* a = Active(doc))
         if (a->kind == Kind::Text)
         {
            PushUndoCheckpoint("Convert to shapes");
            if (const int vid = doc->ConvertTextToShapes(a->id))
            {
               // Straight into Direct select on the first letter: its anchors and handles show, a click picks another.
               sSel.assign(1, vid);
               sTool = kNode;
               sVecTarget = 0;
               sItem = 0;
               sItemLayer = vid;
               Touch();
            }
         }
      break;
   case Pending::AddNode:
   {
      PushUndoCheckpoint("Add node as layer");
      AddNodeLayer(doc, todo.uid, nullptr);
      break;
   }
   case Pending::ReplaceNode:
   {
      const int id = sSel.empty() ? 0 : sSel.back();
      PushUndoCheckpoint("Replace layer source");
      ReplaceSource(doc, id, todo.uid);
      break;
   }
   case Pending::None: break;
   }
}

void DrawDockMenu(float top, float bottom)
{
   const ImVec2 mn(ImGui::GetWindowPos().x, top), mx(mn.x + ImGui::GetWindowSize().x, bottom);
   if (MenuParts::RightPressed() && ImGui::IsMouseHoveringRect(mn, mx) && !ImGui::IsAnyItemHovered() &&
       ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))
      ImGui::OpenPopup("##v2ddockmenu");
   if (MenuParts::TestOpen("##v2ddockmenu"))
      ImGui::OpenPopup("##v2ddockmenu");
   if (MenuParts::BeginPopup("##v2ddockmenu"))
   {
      if (MenuParts::SubMenu(T("Dock Position")))
      {
         DrawViewDockMenuItems(2);
         ImGui::EndMenu();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Close 2D View")))
         gView2DOpen = false;
      MenuParts::EndPopup();
   }
}

// A .psd or .ora opened as a new document, its layers as paint layers. False (and nothing added) when it does not read.

bool OpenLayeredFile(const std::string& path, ImVec2 at)
{
   std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
   const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
   Scene2DNode read;
   std::string err;
   static const std::vector<std::string> kOra = { "ora" };
   const bool ora = HasExtension(path, kOra);
   if (bytes.empty() || !(ora ? read.LoadOra(bytes, &err) : read.LoadPsd(bytes, &err)))
   {
      fprintf(stderr, "[2D View] could not open %s: %s\n", path.c_str(), err.empty() ? "unreadable" : err.c_str());
      return false;
   }
   PushUndoCheckpoint("Open file");
   return MakeDoc(at.x, at.y, read.DocText()) != nullptr;
}

void ExportLayerMenu(Scene2DNode* doc, int id)
{
   static const char* kMethods[] = { "nearest", "bilinear", "bicubic" };
   static const char* kMethodNames[] = { "Nearest Neighbour", "Bilinear", "Bicubic" };
   static const int kScales[] = { 50, 100, 200, 400 };
   if (!MenuParts::SubMenu(T("Export Layer")))
      return;
   // Export As / Quick Export as PNG: the layer at full size, the resampling below.
   static const char* const kExportAs[] = { "Export As...", "Quick Export as PNG" };
   for (int quick = 0; quick < 2; quick++)
      if (MenuParts::Item(T(kExportAs[quick])) && !AuditNoDialog())
      {
         const std::string path = Platform::SaveLayeredDialog("layer.png", "png");
         std::string err;
         if (!path.empty() && !doc->ExportLayerPng(id, path, 100, kMethods[sExportLayerMethod], &err))
            fprintf(stderr, "[2D View] could not export the layer (%s)\n", err.c_str());
         else if (!path.empty())
            sLastRender = path;
      }
   MenuParts::Separator();
   for (int m = 0; m < 3; m++)
      if (MenuParts::Item(T(kMethodNames[m]), nullptr, sExportLayerMethod == m))
         sExportLayerMethod = m;
   MenuParts::Separator();
   for (int pct : kScales)
      if (MenuParts::Item((std::to_string(pct) + "%...").c_str()) && !AuditNoDialog())
      {
         const std::string path = Platform::SaveLayeredDialog("layer.png", "png");
         std::string err;
         if (!path.empty() && !doc->ExportLayerPng(id, path, pct, kMethods[sExportLayerMethod], &err))
            fprintf(stderr, "[2D View] could not export the layer (%s)\n", err.c_str());
         else if (!path.empty())
            sLastRender = path;
      }
   ImGui::EndMenu();
}

void ExportLayered(Scene2DNode* doc, const char* ext)
{
   if (doc == nullptr || AuditNoDialog())
      return;
   const std::string path = Platform::SaveLayeredDialog(std::string("infinite_2d.") + ext, ext);
   if (path.empty())
      return;
   static int frame = 6000000;
   std::vector<uint8_t> bytes;
   std::string note;
   const bool ok = std::strcmp(ext, "ora") == 0 ? doc->SaveOra(bytes, ++frame) : doc->SavePsd(bytes, ++frame, &note);
   if (ok && !note.empty())
   {
      sExportNote = "PSD: " + note;
      sExportNoteT = ImGui::GetTime();
   }
   std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
   if (!ok || !out.write((const char*)bytes.data(), (std::streamsize)bytes.size()))
      fprintf(stderr, "[2D View] could not write %s\n", path.c_str());
   else
      sLastRender = path;
}

// Files dropped on the 2D View: a still image becomes a pixel layer; a live source (video, model) spawns its

// node, visible on the canvas, and lands as a layer centred on the drop point. Returns the layers added.

int DropFiles(Scene2DNode* doc, const std::vector<std::string>& files, ImVec2 docPt)
{
   static const std::vector<std::string> kModels = { "obj", "ply", "stl", "usd", "usda", "usdc", "usdz", "abc" };
   static const std::vector<std::string> kGltf = { "gltf", "glb" };
   static const std::vector<std::string> kSvg = { "svg" };
   static const std::vector<std::string> kLayered = { "psd", "ora" };
   GraphNode* self = DocGraphNode();
   const ImVec2 base = self != nullptr ? NodePos(*self) : ImVec2(0, 0);
   const bool wasSuppressed = gSuppressUndoCheckpoints;
   PushUndoCheckpoint("Drop into 2D View");
   gSuppressUndoCheckpoints = true;
   int added = 0;
   auto place = [&](GraphNode* gn) {   // a live source (video, model) stays a visible node on the canvas
      if (gn == nullptr)
         return;
      const ImVec2 at(docPt.x + tok::view2d_drop_files_ratio * (float)added, docPt.y + tok::view2d_drop_files_ratio * (float)added);
      if (AddNodeLayer(doc, gn->uid, &at) != 0)
         added++;
   };
   float row = 0.0f;
   for (const std::string& path : files)
   {
      const ImVec2 spot(base.x - tok::view2d_drop_files_span, base.y + row);
      row += tok::view2d_row;
      if (HasExtension(path, kSvg))
      {
         if (ImportSvgInto(doc, path))
            added++;
      }
      else if (HasExtension(path, kLayered))
      {
         // A layered file is a document of its own.
         if (OpenLayeredFile(path, spot))
            added++;
      }
      else if (HasExtension(path, kGltf))
      {
         for (int index : SpawnGltfParts(path, spot.x, spot.y))
            place(FindNodeByIndex(index));
      }
      else if (HasExtension(path, kModels))
      {
         GraphNode* gn = SpawnNode("Model 3D", "3D", spot.x, spot.y);
         if (gn != nullptr)
            static_cast<ModelSourceNode*>(gn->node.get())->Load(path);
         place(gn);
      }
      else if (HasExtension(path, MediaExtensions::Video()))
      {
         GraphNode* gn = SpawnNode("Video", "Source", spot.x, spot.y);
         if (gn != nullptr)
            static_cast<VideoSourceNode*>(gn->node.get())->Open(path);
         place(gn);
      }
      else if (HasExtension(path, MediaExtensions::Image()))
      {
         // A still image is pixels: it lands as a native pixel layer, centred on the drop point.
         int w = 0, h = 0, ch = 0;
         std::vector<unsigned char> bytes;
         if (std::ifstream f(AppPaths::FsPath(path), std::ios::binary); f)
            bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
         if (unsigned char* img = bytes.empty() ? nullptr : stbi_load_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &ch, 4))
         {
            const std::vector<uint8_t> rgba(img, img + (size_t)w * h * tok::view2d_rgba_scale);
            stbi_image_free(img);
            const size_t slash = path.find_last_of("/\\");
            std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
            if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0)
               name.resize(dot);
            const int x = (int)std::lround(docPt.x + tok::view2d_drop_files_ratio * (float)added) - w / tok::view2d_infinite_view2_dtest_scale;
            const int y = (int)std::lround(docPt.y + tok::view2d_drop_files_ratio * (float)added) - h / tok::view2d_infinite_view2_dtest_scale;
            Layer* a = Active(doc);
            if (const int nid = doc->AddFileLayer(0, name, x, y, w, h, rgba, a != nullptr ? a->id : 0))
            {
               doc->Commit();
               SelectOnly(nid);
               added++;
            }
         }
      }
      // Anything else (audio, patches, plugins) has no picture to put on a layer.
   }
   gSuppressUndoCheckpoints = wasSuppressed;
   if (added > 0)
      gPatchDirty = true;
   return added;
}

void OpenAsk(int what, float v0, float v1, float v2, bool b)
{
   sAsk = Ask();
   sAsk.what = what;
   sAsk.v[0] = v0, sAsk.v[1] = v1, sAsk.v[2] = v2;
   sAsk.b = b;
   sAsk.open = true;
}

void OpenTransformSelection() { OpenAsk(kAskSelXf, params::view2d::kAskScalePct, params::view2d::kAskScalePct, 0.0f); }

bool GuideSelValid(Scene2DNode* doc)
{
   const Scene2DNode::Document& d = doc->Doc();
   return sGuideSel >= 0 && sGuideSel < (int)(sGuideSelAxis == 0 ? d.guidesX.size() : d.guidesY.size());
}

// Edit > Fade (PhotoCraft edit_menu_cmds/fade.rs, Normal mode): the active paint layer goes back towards the state

// before the last step, before + opacity x (after - before). That is the Undo brush from the previous History state

// at 1 - opacity over the layer (inside the selection, as the step was). The History source is put back after.

bool CanFade(Scene2DNode* doc)
{
   const Layer* a = Active(doc);
   return a != nullptr && a->kind == Kind::Paint && !gUndoStack.empty() && !doc->quickMask;
}

bool FadeLastStep(Scene2DNode* doc, float opacity)
{
   if (!CanFade(doc))
      return false;
   const int src = doc->HistorySource();
   const long long depth = doc->HistorySourceDepth();
   if (!SetHistorySourceFromState(1, 0))
      return false;
   PushUndoCheckpoint("Fade");
   const bool ok = doc->FillFromHistory(Active(doc)->id, 1.0f - std::clamp(opacity, 0.0f, 1.0f));
   if (src == Scene2DNode::kSourceState && depth >= 0)
      SetHistorySourceFromState((int)((long long)HistoryCurrentDepth() - depth), 0);
   else if (src == Scene2DNode::kSourceNone)
      doc->DropHistorySource();
   else
      doc->SetHistorySource(src);
   return ok;
}

void RunAsk(Scene2DNode* doc)
{
   namespace pv = params::view2d;
   Scene2DNode::Document& d = doc->Doc();
   Layer* a = Active(doc);
   const size_t undo0 = gUndoStack.size();
   std::string err;
   switch (sAsk.what)
   {
      case kAskArbitrary:
         PushUndoCheckpoint("Rotate canvas");
         doc->RotateCanvas(sAsk.b ? -sAsk.v[0] : sAsk.v[0]);
         break;
      case kAskGuide:
         PushUndoCheckpoint("New guide");
         d.guidesOn = true;
         (sAsk.b ? d.guidesX : d.guidesY).push_back(sAsk.v[0]);
         doc->Commit();
         break;
      case kAskLayout:
      {
         PushUndoCheckpoint("New guide layout");
         d.guidesOn = true;
         const float m = std::max(0.0f, sAsk.v[2]);
         const int cols = (int)std::lround(sAsk.v[0]), rows = (int)std::lround(sAsk.v[1]);
         auto add = [](std::vector<float>& to, float g)
         {
            for (float h : to)
               if (std::fabs(h - g) < pv::kGuideSame)
                  return;
            to.push_back(g);
         };
         for (int i = 0; cols > 0 && i <= cols; i++)
            add(d.guidesX, m + (d.w - m - m) * (float)i / (float)cols);
         for (int i = 0; rows > 0 && i <= rows; i++)
            add(d.guidesY, m + (d.h - m - m) * (float)i / (float)rows);
         doc->Commit();
         break;
      }
      case kAskEditGuide:
         if (!GuideSelValid(doc))
            break;
         PushUndoCheckpoint("Edit guide");
         {
            std::vector<float>& from = sGuideSelAxis == 0 ? d.guidesX : d.guidesY;
            from.erase(from.begin() + sGuideSel);
            std::vector<float>& to = sAsk.b ? d.guidesX : d.guidesY;
            to.push_back(sAsk.v[0]);
            sGuideSelAxis = sAsk.b ? 0 : 1;
            sGuideSel = (int)to.size() - 1;
         }
         doc->Commit();
         break;
      case kAskDefringe:
      case kAskDecon:
         if (a == nullptr)
            break;
         PushUndoCheckpoint(sAsk.what == kAskDefringe ? "Defringe" : "Color decontaminate");
         if (!doc->Matting(a->id, sAsk.what == kAskDefringe ? 0 : 3, (int)std::lround(sAsk.v[0]), &err))
            RollbackUndoTo(undo0);
         break;
      case kAskScaleFx:
      {
         PushUndoCheckpoint("Scale effects");
         bool any = false;
         for (int id : sSel)
            any = doc->ScaleEffects(id, sAsk.v[0]) || any;
         if (!any)
            RollbackUndoTo(undo0);
         break;
      }
      case kAskCaScale:
      {
         if (a == nullptr || a->kind != Kind::Paint || a->pw <= 0 || a->ph <= 0)
            break;
         const int w = a->pw, h = a->ph;
         PushUndoCheckpoint("Content-aware scale");
         const int nw = std::max(1, (int)std::lround(w * sAsk.v[0] / pv::kAskScalePct));
         const int nh = std::max(1, (int)std::lround(h * sAsk.v[1] / pv::kAskScalePct));
         if (!doc->ContentAwareScale(a->id, nw, nh))
            RollbackUndoTo(undo0);
         break;
      }
      case kAskSelXf:
         SelStep("Transform selection");
         if (!doc->TransformSelection(sAsk.v[0] / pv::kAskScalePct, sAsk.v[1] / pv::kAskScalePct, sAsk.v[2]))
            RollbackUndoTo(undo0);
         break;
      case kAskClut:
      {
         const std::string cube = doc->ColorLookupCube((int)std::lround(sAsk.v[0]), sAsk.a, &err);
         if (cube.empty() || AuditNoDialog())
            break;
         const std::string path = Platform::SaveLayeredDialog("lookup.cube", "cube");
         if (path.empty())
            break;
         std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
         if (!out.write(cube.data(), (std::streamsize)cube.size()))
            err = "could not write " + path;
         break;
      }
      case kAskFade:
         if (!FadeLastStep(doc, sAsk.v[0] / pv::kAskScalePct))
            RollbackUndoTo(undo0);
         break;
      case kAskLight:
         PushUndoCheckpoint("Global light");
         doc->SetGlobalLight(sAsk.v[0]);
         break;
      case kAskFind:
         PushUndoCheckpoint("Find and replace text");
         if (doc->FindReplaceText(sAsk.a, sAsk.c, sAsk.b) == 0)
            RollbackUndoTo(undo0);
         break;
      default: break;
   }
   if (!err.empty())
      fprintf(stderr, "[2D View] %s\n", err.c_str());
   Touch();
}

void AskDialog(Scene2DNode* doc)
{
   namespace pv = params::view2d;
   if (sAsk.open)
   {
      ImGui::OpenPopup("##v2dask");
      sAsk.open = false;
   }
   if (!MenuParts::BeginPopup("##v2dask"))
      return;
   static const char* const kTitles[] = { "", "Arbitrary Rotation", "New Guide", "New Guide Layout", "Edit Guide", "Defringe",
                                          "Color Decontaminate", "Scale Effects", "Global Light", "Find and Replace Text",
                                          "Content-Aware Scale", "Fade", "Colour Lookup Tables", "Transform Selection" };
   ImGui::TextUnformatted(T(kTitles[std::clamp(sAsk.what, 0, (int)(sizeof kTitles / sizeof kTitles[0]) - 1)]));
   bool enter = false;
   switch (sAsk.what)
   {
      case kAskArbitrary:
         DragRow(T("Angle"), &sAsk.v[0], 1.0f, "%.1f°", pv::kAskDegLo, pv::kAskDegHi);
         MenuParts::Check(T("Counter clockwise"), &sAsk.b);
         break;
      case kAskGuide:
      case kAskEditGuide:
         MenuParts::Check(T("Vertical"), &sAsk.b);
         DragRow(T("Position"), &sAsk.v[0], 1.0f, "%.0f px", pv::kAskPosLo, pv::kAskPosHi);
         break;
      case kAskLayout:
         DragRow(T("Columns"), &sAsk.v[0], 1.0f, "%.0f", 0.0f, pv::kAskCountHi);
         DragRow(T("Rows"), &sAsk.v[1], 1.0f, "%.0f", 0.0f, pv::kAskCountHi);
         DragRow(T("Margin"), &sAsk.v[2], 1.0f, "%.0f px", 0.0f, pv::kAskPosHi);
         break;
      case kAskDefringe:
         DragRow(T("Width"), &sAsk.v[0], 1.0f, "%.0f px", 1.0f, pv::kAskDefringeHi);
         break;
      case kAskDecon:
         DragRow(T("Amount"), &sAsk.v[0], 1.0f, "%.0f%%", pv::loc_lo, pv::loc_hi);
         break;
      case kAskScaleFx:
         DragRow(T("Scale"), &sAsk.v[0], 1.0f, "%.0f%%", 1.0f, pv::kAskScaleHi);
         break;
      case kAskCaScale:
         DragRow(T("Width"), &sAsk.v[0], 1.0f, "%.0f%%", pv::kAskCaScaleLo, pv::kAskCaScaleHi);
         DragRow(T("Height"), &sAsk.v[1], 1.0f, "%.0f%%", pv::kAskCaScaleLo, pv::kAskCaScaleHi);
         break;
      case kAskSelXf:
         DragRow(T("Width"), &sAsk.v[0], 1.0f, "%.0f%%", pv::kAskCaScaleLo, pv::kAskCaScaleHi);
         DragRow(T("Height"), &sAsk.v[1], 1.0f, "%.0f%%", pv::kAskCaScaleLo, pv::kAskCaScaleHi);
         DragRow(T("Angle"), &sAsk.v[2], 1.0f, "%.1f°", pv::kAskDegLo, pv::kAskDegHi);
         break;
      case kAskClut:
         DragRow(T("Grid Points"), &sAsk.v[0], 1.0f, "%.0f", pv::kClutLo, pv::kClutHi);
         FieldLabel(T("Title"));
         enter = FieldWell::InputText("##v2dcluttitle", sAsk.a, sizeof sAsk.a, ImGuiInputTextFlags_EnterReturnsTrue) || enter;
         break;
      case kAskFade:
         DragRow(T("Opacity"), &sAsk.v[0], 1.0f, "%.0f%%", 0.0f, pv::kAskScalePct);
         break;
      case kAskLight:
         DragRow(T("Angle"), &sAsk.v[0], 1.0f, "%.0f°", pv::kAskLightLo, pv::kAskLightHi);
         break;
      case kAskFind:
         if (ImGui::IsWindowAppearing())
            UiInteract::FocusHere();
         FieldLabel(T("Find"));
         enter = FieldWell::InputText("##v2dfindtext", sAsk.a, sizeof sAsk.a, ImGuiInputTextFlags_EnterReturnsTrue) || enter;
         FieldLabel(T("Change to"));
         enter = FieldWell::InputText("##v2dchangeto", sAsk.c, sizeof sAsk.c, ImGuiInputTextFlags_EnterReturnsTrue) || enter;
         MenuParts::Check(T("Case sensitive"), &sAsk.b);
         break;
      default: break;
   }
   const bool ok = ActionButton::Draw(T("OK"), ImVec2(0.0f, 0.0f), ActionButton::Kind::Plain);
   if ((ok || enter) && doc != nullptr)
   {
      RunAsk(doc);
      ImGui::CloseCurrentPopup();
   }
   MenuParts::EndPopup();
}

// Edit > Content-Aware Fill: the selection rebuilt from around it (the Remove fill, limited to the selection).

void ContentAwareFill(Scene2DNode* doc)
{
   Layer* a = Active(doc);
   float lo[2], hi[2];
   if (a == nullptr || !doc->SelectionBounds(lo, hi))
      return;
   Scene2DNode::RemoveStroke st;
   st.size = params::view2d::kAskFillRing;
   st.xy = { lo[0] - 1.0f, lo[1] - 1.0f, hi[0] + 1.0f, lo[1] - 1.0f, hi[0] + 1.0f, hi[1] + 1.0f, lo[0] - 1.0f, hi[1] + 1.0f, lo[0] - 1.0f, lo[1] - 1.0f };
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint("Content-aware fill");
   if (doc->Remove(a->id, { st }, false, false) == 0)
      RollbackUndoTo(undo0);
   Touch();
}

// Edit > Paste Special > Paste Into / Paste Outside: the paste, masked to the selection (or to what is outside it).

void PasteMasked(Scene2DNode* doc, bool outside)
{
   if (!doc->HasSelection())
      return;
   const std::vector<int> before = sSel;
   if (!PasteFromOs(doc))
   {
      if (sClip.empty())
         return;
      PushUndoCheckpoint("Paste layer");
      Layer* a = Active(doc);
      sSel = doc->PasteLayers(ClipFor(doc), a != nullptr ? a->id : 0, 0.0f, 0.0f);
   }
   if (sSel == before || sSel.empty())
      return;
   for (int id : sSel)
   {
      doc->MaskFromSelection(id);
      if (outside)
         doc->InvertPixelMask(id);
   }
   doc->Deselect();
   Touch();
}

void SetLayersLocked(Scene2DNode* doc, bool on)
{
   PushUndoCheckpoint(on ? "Lock layers" : "Unlock layers");
   for (int id : sSel)
      if (Layer* l = doc->FindLayer(id))
         l->lock = on ? (l->lock | Scene2DNode::kLockAll) : (l->lock & ~(unsigned)Scene2DNode::kLockAll);
   doc->Commit();
   Touch();
}

void ClearFx(Scene2DNode* doc, bool hideOnly)
{
   const size_t undo0 = gUndoStack.size();
   PushUndoCheckpoint(hideOnly ? "Hide all effects" : "Clear layer style");
   bool any = false;
   for (int id : sSel)
      if (Layer* l = doc->FindLayer(id))
      {
         any = any || l->AnyFx() || (!hideOnly && !l->fxMore.empty());
         for (int i = 0; i < Scene2DNode::kFxCount; i++)
         {
            if (!hideOnly)
               l->fx[i] = Scene2DNode::FxDefault(i);
            l->fx[i].on = false;
         }
         if (hideOnly)
            for (auto& m : l->fxMore)
               m.second.on = false;
         else
            l->fxMore.clear();
      }
   if (!any)
   {
      RollbackUndoTo(undo0);
      return;
   }
   doc->Commit();
   Touch();
}

std::string SafeFileName(std::string s)
{
   for (char& ch : s)
      if (!std::isalnum((unsigned char)ch) && ch != '-' && ch != '_' && ch != ' ')
         ch = '_';
   return s.empty() ? std::string("layer") : s;
}

// File > Export > Layers to Files: each picture layer as its own PNG, in the folder of the name picked.

void LayersToFiles(Scene2DNode* doc)
{
   if (AuditNoDialog())
      return;
   const std::string pick = Platform::SaveLayeredDialog("layer.png", "png");
   if (pick.empty())
      return;
   const std::filesystem::path dir = std::filesystem::u8path(pick).parent_path();
   int n = 0;
   for (const Layer& l : doc->Layers())
   {
      if (l.kind == Kind::Group || l.kind == Kind::Adjust)
         continue;
      const std::string file = (dir / std::filesystem::u8path(std::to_string(++n) + " " + SafeFileName(LayerName(l)) + ".png")).u8string();
      std::string err;
      if (!doc->ExportLayerPng(l.id, file, 100, "bilinear", &err))
         fprintf(stderr, "[2D View] could not export layer %d (%s)\n", l.id, err.c_str());
      else
         sLastRender = file;
   }
}

// File > Export > Paths to Illustrator: the document's paths as an SVG file.

void PathsToIllustrator(Scene2DNode* doc)
{
   if (AuditNoDialog())
      return;
   const std::string svg = doc->PathsSvg();
   const std::string path = svg.empty() ? std::string() : Platform::SaveLayeredDialog("paths.svg", "svg");
   if (path.empty())
      return;
   std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
   if (!out.write(svg.data(), (std::streamsize)svg.size()))
      fprintf(stderr, "[2D View] could not write %s\n", path.c_str());
}

void QuickExportPng()
{
   const int keep = sImageFormat;
   sImageFormat = 0;
   RenderImage();
   sImageFormat = keep;
}

void PlaceEmbedded(Scene2DNode* doc)
{
   if (AuditNoDialog())
      return;
   const std::string path = Platform::OpenImageDialog();
   if (!path.empty())
      DropFiles(doc, { path }, ImVec2(doc->Doc().w * 0.5f, doc->Doc().h * 0.5f));
}

void ExportSubMenu(Scene2DNode* doc)
{
   if (!MenuParts::SubMenu(T("Export"), doc != nullptr))
      return;
   if (MenuParts::Item(T("Export As..."))) sPending.what = Pending::RenderImage;
   if (MenuParts::Item(T("Quick Export as PNG"))) QuickExportPng();
   if (MenuParts::Item(T("Layers to Files..."))) LayersToFiles(doc);
   if (MenuParts::Item(T("Paths to Illustrator..."), nullptr, false, !doc->Paths().empty())) PathsToIllustrator(doc);
   if (MenuParts::Item(T("Colour Lookup Tables..."))) OpenAsk(kAskClut, params::view2d::kClutPoints);
   ImGui::EndMenu();
}

void RecordTransform(int kind, float deg, bool vertical)
{
   sLastXf = kind;
   sLastXfDeg = deg;
   sLastXfVert = vertical;
}

void PhotoMenus(Scene2DNode* doc)
{
   Layer* a = Active(doc);
   const bool any = !sSel.empty();
   const bool paint = a != nullptr && a->kind == Kind::Paint;
   const size_t undo0 = gUndoStack.size();
   if (MenuParts::SubMenu(T("Edit")))
   {
      if (MenuParts::Item(T("Fade..."), nullptr, false, CanFade(doc))) OpenAsk(kAskFade, params::view2d::kAskScalePct);
      if (MenuParts::Item(T("Content-Aware Fill..."), nullptr, false, paint && doc->HasSelection())) ContentAwareFill(doc);
      if (MenuParts::Item(T("Content-Aware Scale..."), nullptr, false, paint))
         OpenAsk(kAskCaScale, params::view2d::kAskScalePct, params::view2d::kAskScalePct);
      if (MenuParts::Item(T("Define Brush Preset..."))) DefineBrushPreset(doc);
      const Shape* pickedPath = PickedItem(doc);
      if (MenuParts::Item(T("Define Custom Shape..."), nullptr, false, pickedPath != nullptr && pickedPath->type == Shape::kPath && pickedPath->Anchors() >= 2))
      {
         const int made = DefineCustomShape(*pickedPath);
         if (made >= 0)
            sShapeKind = kShapeKinds + made;
      }
      if (MenuParts::Item(T("Find and Replace Text..."), nullptr, false, doc->HasTextLayer())) OpenAsk(kAskFind);
      if (MenuParts::SubMenu(T("Paste Special"), doc->HasSelection()))
      {
         if (MenuParts::Item(T("Paste Into"))) PasteMasked(doc, false);
         if (MenuParts::Item(T("Paste Outside"))) PasteMasked(doc, true);
         ImGui::EndMenu();
      }
      ImGui::EndMenu();
   }
   if (MenuParts::SubMenu(T("Image")))
   {
      if (MenuParts::Item(T("Trim Transparent Edges"))) TrimDocument(doc);
      if (MenuParts::Item(T("Trim Top Left Colour"))) TrimByCornerColour(doc, false);
      if (MenuParts::Item(T("Trim Bottom Right Colour"))) TrimByCornerColour(doc, true);
      if (MenuParts::Item(T("Crop and Straighten Photos"), nullptr, false, any))
      {
         PushUndoCheckpoint("Crop and Straighten Photos");
         if (doc->StraightenPhotos(sSel.back()) == 0)
            gUndoStack.pop_back();
      }
      MenuParts::Separator();
      if (MenuParts::Item(T("Reveal All")))
      {
         PushUndoCheckpoint("Reveal all");
         if (!doc->RevealAll())
            RollbackUndoTo(undo0);
         Touch();
      }
      static const char* const kTone[3] = { "Auto Tone", "Auto Contrast", "Auto Colour" };
      for (int m = 0; m < 3; m++)
         if (MenuParts::Item(T(kTone[m]), nullptr, false, paint))
         {
            PushUndoCheckpoint(kTone[m]);
            if (!doc->AutoTone(a->id, m + 1))
               RollbackUndoTo(undo0);
            Touch();
         }
      if (MenuParts::SubMenu(T("Adjustments"), paint))
      {
         if (MenuParts::Item(T("Equalize")))
         {
            PushUndoCheckpoint("Equalize");
            if (!doc->AutoTone(a->id, 0))
               RollbackUndoTo(undo0);
            Touch();
         }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Image Rotation")))
      {
         static const char* const kTurn[3] = { "180°", "90° Clockwise", "90° Counter Clockwise" };
         static const float kTurnDeg[3] = { 180.0f, 90.0f, -90.0f };
         for (int i = 0; i < 3; i++)
            if (MenuParts::Item(T(kTurn[i])))
            {
               PushUndoCheckpoint("Rotate canvas");
               doc->RotateCanvas(kTurnDeg[i]);
               Touch();
            }
         if (MenuParts::Item(T("Arbitrary..."))) OpenAsk(kAskArbitrary, params::view2d::kAskArbitraryDeg);
         MenuParts::Separator();
         if (MenuParts::Item(T("Flip Canvas Horizontal"))) { PushUndoCheckpoint("Flip canvas horizontal"); doc->FlipCanvas(false); Touch(); }
         if (MenuParts::Item(T("Flip Canvas Vertical"))) { PushUndoCheckpoint("Flip canvas vertical"); doc->FlipCanvas(true); Touch(); }
         ImGui::EndMenu();
      }
      // Trim (Photoshop's Image > Trim) and Crop and Straighten Photos.
      MenuParts::Separator();
      if (MenuParts::Item(T("Trim Transparent Edges"))) TrimDocument(doc);
      if (MenuParts::Item(T("Trim Top Left Colour"))) TrimByCornerColour(doc, false);
      if (MenuParts::Item(T("Trim Bottom Right Colour"))) TrimByCornerColour(doc, true);
      if (!sSel.empty() && MenuParts::Item(T("Crop and Straighten Photos")))
      {
         PushUndoCheckpoint("Crop and Straighten Photos");
         if (doc->StraightenPhotos(sSel.back()) == 0)
            gUndoStack.pop_back();
      }
      ImGui::EndMenu();
   }
   if (MenuParts::SubMenu(T("Layer")))
   {
      if (MenuParts::SubMenu(T("New")))
      {
         if (MenuParts::Item(T("New Type Layer")))
         {
            PushUndoCheckpoint(Scene2DNode::NewTypeLayerName(false, false));
            const int id = PlaceNew(doc, doc->AddTextLayer("", doc->Doc().w * 0.5f, doc->Doc().h * 0.5f, 0.0f, NewAbove(doc))).id;
            SelectOnly(id);
            sTool = kText;
            BeginTextEdit(doc, id);
         }
         if (MenuParts::Item(T("New Shape Layer")))
         {
            sTool = kShape;
            sPending.what = Pending::AddVector;
         }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("New Fill Layer")))
      {
         if (MenuParts::Item(T("Solid Colour..."))) sPending.what = Pending::AddFill;
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Layer Style"), any))
      {
         if (MenuParts::Item(T("Blending Options...")))
         {
            sTab = 1;
            sSideOpen = true;
         }
         if (MenuParts::Item(T("Copy Layer Style"), nullptr, false, a != nullptr)) CopyLayerEffects(*a);
         if (MenuParts::Item(T("Paste Layer Style"), nullptr, false, HasCopiedEffects()))
            for (int id : std::vector<int>(sSel))
               PasteLayerEffects(doc, id);
         if (MenuParts::Item(T("Clear Layer Style"))) ClearFx(doc, false);
         MenuParts::Separator();
         if (MenuParts::Item(T("Create Layer"), nullptr, false, a != nullptr && a->AnyFx()))
         {
            static int sFxFrame = 1 << 21;
            PushUndoCheckpoint("Create layers from style");
            if (doc->FxToLayers(a->id, ++sFxFrame).empty())
               RollbackUndoTo(undo0);
            Touch();
         }
         if (MenuParts::Item(T("Hide All Effects"))) ClearFx(doc, true);
         if (MenuParts::Item(T("Scale Effects..."))) OpenAsk(kAskScaleFx, params::view2d::kAskScalePct);
         if (MenuParts::Item(T("Global Light..."))) OpenAsk(kAskLight, params::view2d::kAskLightDeg);
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Layer Mask"), a != nullptr && a->kind != Kind::Group && !a->HasPixelMask()))
      {
         if (MenuParts::Item(T("Reveal All"))) sPending.what = Pending::AddMask;
         if (MenuParts::Item(T("Hide All")))
         {
            PushUndoCheckpoint("Add layer mask");
            if (doc->AddPixelMask(a->id))
               doc->InvertPixelMask(a->id);
            sEditMask = true;
            sEditFxMask = false;
            Touch();
         }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Vector Mask"), a != nullptr))
      {
         if (MenuParts::Item(T("Vector Mask from Current Path"), nullptr, false, doc->FindPath(Scene2DNode::kWorkPath) != nullptr))
         {
            PushUndoCheckpoint("Vector mask from path");
            if (!doc->VectorMaskFromPath(a->id))
               RollbackUndoTo(undo0);
            Touch();
         }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Matting"), paint))
      {
         if (MenuParts::Item(T("Colour Decontaminate..."))) OpenAsk(kAskDecon, params::view2d::loc_hi);
         if (MenuParts::Item(T("Defringe..."))) OpenAsk(kAskDefringe, 1.0f);
         static const char* const kMattes[] = { "Remove Black Matte", "Remove White Matte" };
         for (int m = 1; m <= 2; m++)
            if (MenuParts::Item(T(kMattes[m - 1])))
            {
               PushUndoCheckpoint(m == 1 ? "Remove black matte" : "Remove white matte");
               if (!doc->Matting(a->id, m))
                  RollbackUndoTo(undo0);
               Touch();
            }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Rasterize"), a != nullptr && a->kind == Kind::Fill))
      {
         if (MenuParts::Item(T("Fill Content")))
         {
            static int sFillFrame = 1 << 22;
            PushUndoCheckpoint("Rasterize fill content");
            if (const int nid = doc->RasterizeFillLayer(a->id, ++sFillFrame))
               SelectOnly(nid);
            else
               RollbackUndoTo(undo0);
            Touch();
         }
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Delete")))
      {
         if (MenuParts::Item(T("Hidden Layers")))
         {
            std::vector<int> hidden;
            for (const Layer& l : doc->Layers())
               if (!l.visible)
                  hidden.push_back(l.id);
            if (!hidden.empty())
            {
               sSel = hidden;
               DeleteSelected(doc);
            }
         }
         ImGui::EndMenu();
      }
      if (MenuParts::Item(T("Hide Layers"), nullptr, false, any))
      {
         const char* label = "Hide layers";
         for (int id : sSel)
            if (Layer* l = doc->FindLayer(id); l != nullptr && l->visible)
            {
               SetLayerVisible(doc, l, false, label);
               label = nullptr;
            }
         Touch();
      }
      const bool locked = a != nullptr && (a->lock & Scene2DNode::kLockAll) != 0;
      if (MenuParts::Item(T("Lock Layers..."), nullptr, locked, any)) SetLayersLocked(doc, !locked);
      // Photoshop's Layers Panel Options: how new copies are named, whether a new fill layer gets a mask.
      MenuParts::Separator();
      MenuParts::Check(T("Add \"copy\" to Copies"), &Scene2DNode::sCopySuffix);
      MenuParts::Check(T("Default Masks on Fill Layers"), &Scene2DNode::sDefaultFillMasks);
      ImGui::EndMenu();
   }
   if (a != nullptr && sLastFilter >= 0 && MenuParts::SubMenu(T("Filter")))   // only once there is a filter to repeat
   {
      if (MenuParts::Item(T("Last Filter"))) AddNodeEffect(doc, a->id, sLastFilter);
      ImGui::EndMenu();
   }
   if (MenuParts::SubMenu(T("View")))
   {
      const ImVec2 mid((sViewMn.x + sViewMx.x) * 0.5f, (sViewMn.y + sViewMx.y) * 0.5f);
      if (MenuParts::Item(T("Fit on Screen"), Keymap::Text(Keymap::Act::V2Fit))) FitView(doc);
      if (MenuParts::Item(T("Actual Pixels"), Keymap::Text(Keymap::Act::V2ActualPixels)))
      {
         sZoom = 1.0f;
         sPan = ImVec2(0, 0);
      }
      if (MenuParts::Item(T("Reset Rotation"), Keymap::Text(Keymap::Act::V2ResetRotation), false, ViewTurned())) TurnViewAbout(doc, -sViewAngle, mid);
      MenuParts::Separator();
      if (MenuParts::Item(T("Rotate Left"))) TurnViewAbout(doc, -params::view2d::kViewTurnStep, mid);
      if (MenuParts::Item(T("Rotate Right"))) TurnViewAbout(doc, params::view2d::kViewTurnStep, mid);
      MenuParts::Check(T("Extras"), &sExtras);
      MenuParts::Check(T("Proof Colours"), &sProof);
      MenuParts::Check(T("Gamut Warning"), &sGamut);
      if (MenuParts::SubMenu(T("Proof Setup")))
      {
         static const char* const kProofTargets[] = { "Monitor RGB", "Working CMYK", "Working Gray" };
         for (int i = 0; i < 3; i++)
            if (MenuParts::Choice(T(kProofTargets[i]), sProofTarget == i))
               sProofTarget = i;
         ImGui::EndMenu();
      }
      if (MenuParts::SubMenu(T("Show")))
      {
         MenuParts::Check(T("Target Path"), &sShowTargetPath);
         ImGui::EndMenu();
      }
      Scene2DNode::Document& d = doc->Doc();
      if (MenuParts::Item(T("New Guide..."))) OpenAsk(kAskGuide, d.w * 0.5f, 0.0f, 0.0f, true);
      if (MenuParts::Item(T("New Guide Layout..."))) OpenAsk(kAskLayout, params::view2d::kAskLayoutCols, 0.0f, 0.0f);
      if (MenuParts::Item(T("New Guides From Shape"), nullptr, false, a != nullptr))
      {
         float lo[2], hi[2];
         if (doc->Bounds(a->id, lo, hi))
         {
            PushUndoCheckpoint("New guides from shape");
            d.guidesOn = true;
            for (float g : { lo[0], (lo[0] + hi[0]) * 0.5f, hi[0] })
               d.guidesX.push_back(g);
            for (float g : { lo[1], (lo[1] + hi[1]) * 0.5f, hi[1] })
               d.guidesY.push_back(g);
            doc->Commit();
            Touch();
         }
      }
      if (MenuParts::SubMenu(T("Guides")))
      {
         if (MenuParts::Item(T("Lock Guides"), nullptr, d.guidesLocked))
         {
            PushUndoCheckpoint(d.guidesLocked ? "Unlock guides" : "Lock guides");
            d.guidesLocked = !d.guidesLocked;
            doc->Commit();
            Touch();
         }
         const bool picked = GuideSelValid(doc);
         if (MenuParts::Item(T("Clear Selected Guides"), nullptr, false, picked))
         {
            PushUndoCheckpoint("Clear selected guides");
            std::vector<float>& from = sGuideSelAxis == 0 ? d.guidesX : d.guidesY;
            from.erase(from.begin() + sGuideSel);
            sGuideSel = -1;
            doc->Commit();
            Touch();
         }
         if (MenuParts::Item(T("Edit Selected Guides..."), nullptr, false, picked))
            OpenAsk(kAskEditGuide, (sGuideSelAxis == 0 ? d.guidesX : d.guidesY)[(size_t)sGuideSel], 0.0f, 0.0f, sGuideSelAxis == 0);
         ImGui::EndMenu();
      }
      ImGui::EndMenu();
   }
}

void TakeDroppedFiles(Scene2DNode* doc)
{
   if (gDroppedFiles.empty() || !gView2DOpen || gDropPos.x < gView2DRectMin.x || gDropPos.x >= gView2DRectMax.x ||
       gDropPos.y < gView2DRectMin.y || gDropPos.y >= gView2DRectMax.y)
      return;
   const std::vector<std::string> files = std::move(gDroppedFiles);
   gDroppedFiles.clear();
   DropFiles(doc, files, ToDoc(doc, gDropPos));
}

// Another document came to the front: whatever was half-made in the last one ends there.

void OnDocSwitch(Scene2DNode* doc)
{
   (void)doc;
   sTextEdit = 0;
   sCropOn = false;
   sPenItem = -1;
   sItem = -1;
   sItemLayer = 0;
   sAnchor = -1;
   sPoly.clear();
   sOp = Op();
}

void DrawPanel()
{
   InitBrushes();
   SaveBrushesIfChanged();
   FollowCanvasSelection();
   Scene2DNode* doc = FindDoc();
   // The first document is there from the start, for a person. A headless run (--explain, --edit, --frame) has
   // no one at the panel: making one there would add a node the patch never had to what it reports and writes.
   if (doc == nullptr && gHeadlessJob.mode == Headless::Mode::None)
      doc = MakeDoc(0.0f, 0.0f, "");
   if (doc == nullptr)
   {
      gView2DClaimedKeys = false;
      EmptyState::DrawInWindow(T("Nothing in the 2D View yet"), T("Right-click any node and choose Add to 2D View."));
      return;
   }
   if (GraphNode* self = DocGraphNode())
      sDocUid = self->uid;
   if (sSeenDoc != sDocUid)
   {
      OnDocSwitch(doc);
      sSeenDoc = sDocUid;
   }
   doc->Layers();
   PruneSelection(doc);
   if (doc->FindLayer(doc->soloLayer) == nullptr)
      doc->soloLayer = 0;
   sDirty = false;
   PumpStill();
   sPanelHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);

   const float headTop = ImGui::GetCursorScreenPos().y;
   DrawHeader(doc);   // tile height, as Sample Studio's and the Piano Roll's bars
   DrawDockMenu(headTop, ImGui::GetCursorScreenPos().y);
   const ImVec2 avail = Ui::Avail();
   const float gapX = ImGui::GetStyle().ItemSpacing.x;
   const float sideBase = std::min(kSideW, avail.x * 0.5f);
   const float sideW = sSideOpen ? sideBase : 0.0f;
   const float viewW = std::max(tok::view2d_view_w_min, avail.x - sideW - (sSideOpen ? gapX : 0.0f));
   const float statusH = CompactRowH() + ImGui::GetStyle().ItemSpacing.y;
   const float canvasH = std::max(tok::view2d_canvas_h_min, avail.y - statusH);
   const float stripW = StripWidth(StripColumns(canvasH));
   DrawToolStrip(canvasH, doc);
   ActionButton::RowNext();
   ImGui::BeginGroup();
   DrawCanvas(doc, ImVec2(viewW - stripW - tok::space_1, canvasH));
   {
      CompactBar bar;
      DrawStatus(doc);
   }
   ImGui::EndGroup();
   if (sSideOpen)
   {
      ActionButton::RowNext();
      DrawSide(doc, sideW);
   }
   // The clone source stays on the document it was Alt-clicked in: painting in another document copies from it
   // (Photoshop). It drops only when that document is gone.
   if (sHaveCloneSrc && sCloneDocUid != 0 && FindNodeByUid(sCloneDocUid) == nullptr)
   {
      sHaveCloneSrc = sCloneOffsetSet = false;
      sCloneDocUid = 0;
   }
   // A lifted selection goes back down once its drag or free transform is over.
   if (sFloat.id != 0 && sFloat.docUid != sDocUid)
   {
      // Another document came up while a piece floated: it goes down where it was shown, in its own document.
      GraphNode* g = FindNodeByUid(sFloat.docUid);
      if (auto* od = g != nullptr ? dynamic_cast<Scene2DNode*>(g->node.get()) : nullptr)
         DropFloat(od);
      sFloat = Float();
      sOp = Op();
   }
   if (sFloat.id != 0 && sOp.kind == 0 && !FreeTransformOn(doc))
      DropFloat(doc);
   if (sDirty)
      doc->Commit();
   TakeDroppedFiles(doc);
   RunPending(doc);
}
} // namespace app::v2d
