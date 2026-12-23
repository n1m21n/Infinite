#include "app/panels/View2DActions.h"

#include "app/panels/View2DInternal.h"

using nlohmann::json;

namespace app::v2d
{
namespace
{
using MenuParts::AgentRow;

std::string Plain(const std::string& s)
{
   std::string out;
   for (char c : s)
      if (c != '.')
         out += (char)std::tolower((unsigned char)c);
   while (!out.empty() && out.back() == ' ')
      out.pop_back();
   return out;
}

// The rows a right-click would offer, under a name that says which menu they are from.
template <typename F>
void Under(const char* name, F&& rows)
{
   MenuParts::AgentWalk& a = MenuParts::Agent();
   const std::string head = std::string(name) + " > ";
   if (!a.want.empty() && a.want.rfind(head, 0) != 0)
      return;
   a.path.push_back(name);
   rows();
   a.path.pop_back();
}

// One walk through all the menus: listing with an empty `want`, else pressing that row.
bool Walk(Scene2DNode* doc, const std::string& want, std::vector<AgentRow>* rows)
{
   MenuParts::AgentWalk& a = MenuParts::Agent();
   a = {};
   a.on = true;
   a.want = want;
   I18n::KeysOnly(true);
   PhotoMenus(doc);
   if (!a.pressed)
      SelectionMenu(doc);
   if (!a.pressed)
      PathsMenu(doc);
   if (!a.pressed)
      TypeMenu(doc);
   if (!a.pressed)
      SnapshotsMenu(doc);
   if (!a.pressed)
      Under("Document", [&] { DocumentRows(doc); });
   if (!a.pressed)
      Under("Brush Preset", [&] { BrushPresetRows(); });
   if (!a.pressed)
      Under("Trace", [&] { TraceRow(doc); });
   if (!a.pressed)
      Under("Pattern", [&]
      {
         if (MenuParts::Item(T("Define Pattern")))
            DefinePattern(doc);
      });
   if (!a.pressed)
      if (Shape* shape = PickedItem(doc))
         Under("Deform", [&] { DeformRows(*shape); });
   if (!a.pressed)
      if (Layer* l = Active(doc))
         if (l->kind == Kind::Adjust)
         {
            int remove = 0;
            Under("Adjustment", [&] { AdjustmentRows(doc, *l, "v2dadj/" + std::to_string(sDocUid) + "/" + std::to_string(l->id), remove); });
            if (remove != 0)
            {
               PushUndoCheckpoint("Delete adjustment");
               doc->RemoveLayer(remove);
               sSel.clear();
               Touch();
            }
         }
   if (!a.pressed && FreeTransformOn(doc))
      Under("Transform", [&] { FreeTransformMenu(doc); });
   if (!a.pressed && doc->HasSelection())
      Under("Selected Pixels", [&] { PixelSelectionMenu(doc); });
   if (!a.pressed)
      if (Layer* l = Active(doc))
         Under("This Layer", [&] { LayerMenu(doc, l); });
   if (!a.pressed)
      Under("Canvas", [&]
      {
         if (MenuParts::Item("Paste", nullptr, false, CanPaste()))
            sPending.what = Pending::Paste;
         NodeChoiceMenu("Add Node as Layer", doc, Pending::AddNode, 0);
      });
   I18n::KeysOnly(false);
   const bool pressed = a.pressed;
   if (rows != nullptr)
      *rows = std::move(a.rows);
   a = {};
   return pressed;
}

constexpr int kKeyFirst = (int)Keymap::Act::V2Fill, kKeyLast = (int)Keymap::Act::V2DefaultColours;

void PressKey(Scene2DNode* doc, int act)
{
   Keymap::AgentPress() = act;
   HandleDocKeys(doc, true, false, false);
   HandlePixelKeys(doc, true, false);
   HandleLayerKeys(doc, true, false, false, true);
   Keymap::AgentPress() = (int)Keymap::Act::Count;
}

Scene2DNode* NeedDoc(std::string& error)
{
   Scene2DNode* doc = FindDoc();
   if (doc == nullptr)
      error = "there is no 2D document yet; make one by adding a layer: view2d {\"op\":\"add\",\"kind\":\"fill\"}";
   return doc;
}

bool PickLayers(Scene2DNode* doc, const json& want, std::string& error)
{
   std::vector<int> ids;
   for (const json& w : want.is_array() ? want : json::array({ want }))
   {
      const size_t had = ids.size();
      for (const Layer& l : doc->Layers())
         if ((w.is_number() && w.get<int>() == l.id) || (w.is_string() && Plain(w.get<std::string>()) == Plain(LayerName(l))))
         {
            ids.push_back(l.id);
            break;
         }
      if (ids.size() == had)
      {
         error = "no layer " + w.dump() + "; view2d {\"op\":\"layers\"} lists them";
         return false;
      }
   }
   sSel = ids;
   return true;
}

json Picked(Scene2DNode* doc)
{
   json out = json::array();
   for (int id : sSel)
      if (const Layer* l = doc->FindLayer(id))
         out.push_back({ { "id", id }, { "name", LayerName(*l) } });
   return out;
}

// Which row the caller means: its whole path, or its last part when only one menu has it.
bool Resolve(const std::vector<AgentRow>& rows, const std::string& said, AgentRow& row, std::string& error)
{
   const std::string want = Plain(said);
   std::vector<const AgentRow*> hits;
   for (const AgentRow& r : rows)
   {
      if (r.sub)
         continue;
      const std::string p = Plain(r.path);
      if (p == want)
      {
         row = r;
         return true;
      }
      const std::string tail = " > " + want;
      if (p.size() > tail.size() && p.compare(p.size() - tail.size(), tail.size(), tail) == 0)
         hits.push_back(&r);
   }
   // The same command under several menus: the first one that can be pressed now.
   for (const AgentRow* r : hits)
      if (r->enabled)
      {
         row = *r;
         return true;
      }
   if (!hits.empty())
   {
      row = *hits.front();
      return true;
   }
   std::string near;
   int n = 0;
   constexpr int kNear = 6;
   for (const AgentRow& r : rows)
      if (!r.sub && Plain(r.path).find(want) != std::string::npos && n++ < kNear)
         near += (near.empty() ? "" : ", ") + r.path;
   error = "no 2D View action called \"" + said + "\"" + (near.empty() ? "; view2d.actions {\"find\":\"word\"} lists them" : "; near it: " + near);
   return false;
}

// Dialogs a row only opens; the command that does the same with its values.
std::string ClearDialogs(int renameWas)
{
   std::string say;
   if (sFillAsk)
      say = "use view2d {\"op\":\"fill\", …}";
   if (sTraceAsk)
      say = "trace settings are the layer's: use view2d {\"op\":\"set\", …}";
   if (sSnapNameOpen)
      say = "a snapshot's name is typed in the window";
   if (sGroupAsk)
      say = "a new group's name and settings are typed in the window; Group makes one from the picked layers";
   if (sRename != renameWas)
      say = "use view2d {\"op\":\"set\", \"id\":…, \"name\":…}";
   sFillAsk = sTraceAsk = sSnapNameOpen = sGroupAsk = false;
   sRename = renameWas;
   return say;
}
}
}

namespace app
{
using namespace v2d;

bool View2DActions(const json& p, json& r, std::string& error)
{
   Scene2DNode* doc = NeedDoc(error);
   if (doc == nullptr)
      return false;
   const std::vector<int> mine = sSel;
   if (p.contains("layers") && !PickLayers(doc, p["layers"], error))
      return false;
   std::vector<AgentRow> rows;
   Walk(doc, "", &rows);
   sSel = mine;
   const std::string find = Plain(p.value("find", std::string()));
   const int limit = p.value("limit", 80);
   json list = json::array();
   int count = 0;
   auto put = [&](const std::string& path, const std::string& keys, bool enabled, bool checked)
   {
      if (!find.empty() && Plain(path).find(find) == std::string::npos)
         return;
      if (count++ >= limit)
         return;
      json j = { { "action", path } };
      if (!keys.empty())
         j["shortcut"] = keys;
      if (!enabled)
         j["can"] = false;
      if (checked)
         j["on"] = true;
      list.push_back(std::move(j));
   };
   for (const AgentRow& row : rows)
      if (!row.sub)
         put(row.path, row.shortcut, row.enabled, row.checked);
   for (int a = kKeyFirst; a <= kKeyLast; a++)
      put(std::string("Shortcut > ") + Keymap::Of((Keymap::Act)a).name, Keymap::Text((Keymap::Act)a), true, false);
   r = { { "actions", list }, { "count", count } };
   return true;
}

bool View2DAct(const json& p, json& r, std::string& error)
{
   Scene2DNode* doc = NeedDoc(error);
   if (doc == nullptr)
      return false;
   if (gOfflineRender.active)
   {
      error = "a render is running; wait for it to finish";
      return false;
   }
   const std::string said = p.value("action", std::string());
   const std::vector<int> mine = sSel;
   const bool picked = p.contains("layers");
   if (picked && !PickLayers(doc, p["layers"], error))
      return false;
   auto putBack = [&]
   {
      if (!picked)
         return;
      sSel = mine;
      if (Scene2DNode* now = FindDoc())
         sSel.erase(std::remove_if(sSel.begin(), sSel.end(), [&](int id) { return now->FindLayer(id) == nullptr; }), sSel.end());
   };
   std::vector<AgentRow> rows;
   Walk(doc, "", &rows);
   for (int a = kKeyFirst; a <= kKeyLast; a++)
      rows.push_back({ std::string("Shortcut > ") + Keymap::Of((Keymap::Act)a).name, "", true, false, false });
   AgentRow row;
   if (!Resolve(rows, said, row, error))
   {
      putBack();
      return false;
   }
   if (!row.enabled)
   {
      error = "\"" + row.path + "\" is grey now: it does not apply to " +
              (sSel.empty() ? std::string("an empty selection; name the layers to act on in `layers`") : "the picked layers");
      putBack();
      return false;
   }

   const size_t undo0 = gUndoStack.size();
   const int renameWas = sRename;
   sPending = Pending();
   sAsk.open = false;
   sAgentFile = { true, false, p.value("file", std::string()) };
   static const std::string kShortcut = "Shortcut > ";
   if (row.path.rfind(kShortcut, 0) == 0)
   {
      for (int a = kKeyFirst; a <= kKeyLast; a++)
         if (row.path == kShortcut + Keymap::Of((Keymap::Act)a).name)
         {
            PressKey(doc, a);
            break;
         }
   }
   else
      Walk(doc, row.path, nullptr);
   json asked;
   if (sAsk.open)
   {
      // The row's own small question, answered from the call; what is not given keeps the value it opened with.
      if (p.contains("values") && p["values"].is_array())
         for (size_t i = 0; i < std::min<size_t>(p["values"].size(), std::size(sAsk.v)); i++)
            if (p["values"][i].is_number())
               sAsk.v[i] = p["values"][i].get<float>();
      if (p.contains("flag"))
         sAsk.b = p.value("flag", false);
      if (p.contains("text"))
         std::snprintf(sAsk.a, sizeof(sAsk.a), "%s", p.value("text", std::string()).c_str());
      if (p.contains("with"))
         std::snprintf(sAsk.c, sizeof(sAsk.c), "%s", p.value("with", std::string()).c_str());
      asked = { { "values", { sAsk.v[0], sAsk.v[1], sAsk.v[2] } }, { "flag", sAsk.b } };
      RunAsk(doc);
      sAsk.open = false;
      sAsk.what = kAskNone;
   }
   if (sPending.what != Pending::None)
      RunPending(doc);
   bool noName = false;
   if (sPresetRename.open)
   {
      // Rename Preset asks for a name in a popup: `text` is that name.
      sPresetRename.open = false;
      const std::string name = p.value("text", std::string());
      const int got = name.empty() ? -1 : RenamePreset(sPresetRename.user, sPresetRename.brush, sPresetRename.erase, name.c_str());
      if (got >= 0)
         (sPresetRename.erase ? sUserPickErase : sUserPick) = got;
      else
         noName = true;
   }
   const bool noFile = sAgentFile.asked && sAgentFile.path.empty();
   sAgentFile = {};
   const std::string dialog = ClearDialogs(renameWas);

   // However many steps the row took, the agent made one.
   const bool stepped = gUndoStack.size() > undo0;
   if (stepped)
   {
      gUndoStack.erase(gUndoStack.begin() + (std::ptrdiff_t)undo0 + 1, gUndoStack.end());
      gUndoStack.back().label = "Agent: " + row.path;
   }
   Scene2DNode* now = FindDoc();
   if (noName)
   {
      error = "\"" + row.path + "\" wants a new name, not one another preset has, in `text`";
      putBack();
      return false;
   }
   if (noFile || !dialog.empty())
   {
      error = noFile ? "\"" + row.path + "\" needs a file: give its full path in `file`" : "\"" + row.path + "\" only opens a dialog: " + dialog;
      putBack();
      return false;
   }
   r = { { "did", row.path }, { "changed", stepped } };
   if (!asked.is_null())
      r["used"] = asked;
   if (now != nullptr)
   {
      r["selected"] = Picked(now);
      r["layers"] = now->Layers().size();
      if (now->AiSelectWaiting())
         r["selection"] = "analysing";
   }
   putBack();
   Touch();
   return true;
}

// view2d.tool: pick a tool of the 2D View's bar and, given where, do what using it on the canvas does.
// Coordinates are document pixels; a drag is points=[x0,y0,x1,y1,...].
bool View2DTool(const json& p, json& r, std::string& error)
{
   Scene2DNode* doc = NeedDoc(error);
   if (doc == nullptr)
      return false;
   static const char* const kNames[kToolCount] = {
      "move", "crop", "hand", "zoom", "brush", "eraser", "fill", "eyedropper", "marquee", "lasso", "wand", "pen", "points",
      "shape", "text", "gradient", "clone", "heal", "blur", "sharpen", "dodge", "burn", "sponge", "median", "undoBrush",
      "colourReplace", "mixer", "bgErase", "floodErase", "selectionBrush", "objectSelect", "redEye", "blemish", "patch",
      "remove", "meshWarp", "perspective", "stylePick", "measure", "contentMove", "patternStamp" };
   const std::string name = p.value("tool", std::string());
   int tool = -1;
   for (int i = 0; i < kToolCount; i++)
      if (name == kNames[i])
         tool = i;
   static const char* const kModes[kFreeModes] = { "any", "scale", "rotate", "skew", "distort", "perspective" };
   int mode = -1;
   if (p.contains("mode"))
      for (int i = 0; i < kFreeModes; i++)
         if (p.value("mode", std::string()) == kModes[i])
            mode = i;
   if (p.contains("mode") && mode < 0)
   {
      error = "mode is any, scale, rotate, skew, distort or perspective";
      return false;
   }
   if (tool < 0 && mode < 0)
   {
      std::string all;
      for (const char* n : kNames)
         all += (all.empty() ? "" : ", ") + std::string(n);
      error = "tool is one of: " + all;
      return false;
   }
   if (p.contains("layer") && !PickLayers(doc, json::array({ p["layer"] }), error))
      return false;
   if (tool >= 0)
      sTool = tool;
   if (mode >= 0)
      sFreeMode = mode;
   const auto numbers = [&](const char* key) {
      std::vector<float> out;
      for (const json& v : p.value(key, json::array()))
         if (v.is_number())
            out.push_back(v.get<float>());
      return out;
   };
   const std::vector<float> at = numbers("at"), points = numbers("points"), rect = numbers("rect"), quad = numbers("quad"),
                            corners = numbers("corners"), by = numbers("by");
   const bool used = !at.empty() || !points.empty() || !rect.empty() || !quad.empty() || !corners.empty() || !by.empty() ||
                     p.contains("from");
   const std::vector<float> colour = numbers("color");
   if (colour.size() == 3)
      std::copy(colour.begin(), colour.end(), sFg);
   if (p.contains("shape"))
   {
      // Which shape of a vector layer is picked, as clicking it does; the Deform rows act on it.
      sItemLayer = p.contains("layer") && !sSel.empty() ? sSel.front() : (Active(doc) != nullptr ? Active(doc)->id : 0);
      sItem = p.value("shape", 0);
      if (PickedItem(doc) == nullptr)
      {
         error = "layer= a vector layer and shape= its index, from 0";
         return false;
      }
   }
   r = { { "tool", tool >= 0 ? kNames[tool] : kNames[sTool] } };
   if (mode >= 0)
      r["mode"] = kModes[mode];
   if (!used)
      return true;

   Layer* a = Active(doc);
   const auto needPixels = [&]() {
      if (a != nullptr && a->kind == Kind::Paint)
         return true;
      error = "this tool works on a paint layer: give layer= (view2d {\"op\":\"layers\"} lists them)";
      return false;
   };
   const size_t undo0 = gUndoStack.size();
   const auto step = [&](const char* label, bool ok, const char* why) {
      if (ok)
      {
         Touch();
         return true;
      }
      RollbackUndoTo(undo0);
      error = why;
      return false;
   };
   if (mode >= 0 || corners.size() == 8)
   {
      if (corners.size() != 8 || a == nullptr)
      {
         error = "corners wants 8 numbers: how far each corner moves (top left, top right, bottom right, bottom left) on the layer picked";
         return false;
      }
      PushUndoCheckpoint("Distort");
      a->warpOn = true;
      for (int i = 0; i < 8; i++)
         a->warp[i] += corners[(size_t)i];
      return step("Distort", true, "");
   }
   if (tool == kPick)
   {
      float rgb[3] = { 0, 0, 0 };
      if (at.size() != 2 || !doc->Pick(at[0], at[1], rgb, 1, 0))
      {
         error = "at=[x,y] inside the document";
         return false;
      }
      std::copy(rgb, rgb + 3, sFg);
      r["colour"] = { rgb[0], rgb[1], rgb[2] };
      return true;
   }
   if (tool == kMeasure)
   {
      if (points.size() != 4)
      {
         error = "points=[x0,y0,x1,y1]";
         return false;
      }
      const float dx = points[2] - points[0], dy = points[3] - points[1];
      r["length"] = std::hypot(dx, dy);
      r["angle"] = std::atan2(-dy, dx) * 180.0f / 3.14159265f;
      return true;
   }
   if (tool == kCrop)
   {
      if (quad.size() == 8)
      {
         PushUndoCheckpoint("Perspective crop");
         return step("Perspective crop", doc->PerspectiveCrop(quad.data()), "quad is four corners in document pixels, clockwise from top left");
      }
      if (rect.size() != 4)
      {
         error = "rect=[x0,y0,x1,y1] or quad=[8 numbers]";
         return false;
      }
      PushUndoCheckpoint("Crop");
      doc->CropTo(rect[0], rect[1], rect[2], rect[3], p.value("deletePixels", false));
      return step("Crop", true, "");
   }
   if (tool == kStylePick)
   {
      const std::vector<int> keep = sSel;
      if (!p.contains("from") || a == nullptr)
      {
         error = "from= the layer to copy the style of, layer= the one to give it to";
         return false;
      }
      const int to = a->id;
      if (!PickLayers(doc, json::array({ p["from"] }), error))
         return false;
      const int from = sSel.front();
      sSel = keep;
      PushUndoCheckpoint("Paste style");
      return step("Paste style", doc->CopyLayerStyle(from, to, sStyleParts), "that layer has no style to copy");
   }
   if ((tool == kBrush || tool == kEraser) && a != nullptr && a->kind == Kind::Node && doc->CanSurfacePaint(a->id))
   {
      // A 3D object under the brush takes the paint on its surface, as on the canvas.
      BrushEngine::Brush b = ToolBrush();
      b.size = p.value("size", b.size);
      std::copy(sFg, sFg + 3, b.color);
      if (points.size() < 2 || points.size() % 2 != 0)
      {
         error = "points=[x0,y0,x1,y1,...] is the stroke";
         return false;
      }
      PushUndoCheckpoint(tool == kEraser ? "Erase surface" : "Paint surface");
      if (!doc->BeginSurfacePaint(a->id, b, points[0], points[1], 1.0f, 1024))
         return step("Paint surface", false, "the stroke has to start on the object");
      for (size_t i = 2; i + 1 < points.size(); i += 2)
         doc->SurfacePaintTo(points[i], points[i + 1], 1.0f);
      doc->EndPaint();
      r["surface"] = true;
      return step("Paint surface", true, "");
   }
   if (!needPixels())
      return false;
   const int id = a->id;
   if (tool == kBlemish || tool == kFloodErase)
   {
      if (at.size() != 2)
      {
         error = "at=[x,y]";
         return false;
      }
      LivePixelCopy(doc);
      PushUndoCheckpoint(tool == kBlemish ? "Blemish removal" : "Flood erase");
      if (tool == kBlemish)
         return step("Blemish", doc->Blemish(id, at[0], at[1], p.value("size", sBlemishSize) * 0.5f), "nothing to remove there");
      return step("Flood erase", doc->FloodErase(id, at[0], at[1], p.value("tolerance", sTolerance), sContiguous, sAllLayers),
                  "nothing to erase there");
   }
   if (tool == kPatch || tool == kCAMove)
   {
      if (by.size() != 2 || !doc->HasSelection())
      {
         error = "select the area first, then by=[dx,dy]";
         return false;
      }
      PushUndoCheckpoint(tool == kPatch ? "Patch" : "Content-aware move");
      if (tool == kPatch)
         return step("Patch", doc->PatchSelection(id, by[0], by[1], sPatchSrc, sPatchClear), "the patch could not be made there");
      Scene2DNode::CamParams cam;
      cam.dx = by[0];
      cam.dy = by[1];
      std::string why;
      const bool ok = doc->ContentAwareMove(id, cam, &why);
      if (!ok)
      {
         RollbackUndoTo(undo0);
         error = why;
         return false;
      }
      Touch();
      return true;
   }
   if (tool == kMeshWarp)
   {
      // points=[index,dx,dy, ...] on the 4 x 4 grid laid over the layer, numbered left to right, top down.
      float c[8];
      if (points.size() < 3 || points.size() % 3 != 0 || !doc->Corners(*a, c))
      {
         error = "points=[index,dx,dy, ...] with index 0..15";
         return false;
      }
      Scene2DNode::WarpGrid rest;
      Scene2DNode::WarpGridRest(rest, c);
      Scene2DNode::WarpGrid moved = rest;
      moved.deflt = false;
      for (size_t i = 0; i + 2 < points.size(); i += 3)
      {
         const int k = (int)points[i];
         if (k < 0 || k >= moved.Count())
         {
            error = "index is 0..15";
            return false;
         }
         moved.pts[(size_t)k * 2] += points[i + 1];
         moved.pts[(size_t)k * 2 + 1] += points[i + 2];
      }
      const std::vector<std::string> from = a->tiles, mask = a->mtiles;
      PushUndoCheckpoint("Mesh warp");
      return step("Mesh warp", doc->MeshWarp(id, from, moved, true, false, &rest, &mask), "the mesh could not be warped");
   }
   if (points.size() < 2 || points.size() % 2 != 0)
   {
      error = "points=[x0,y0,x1,y1,...] is the stroke";
      return false;
   }
   const float size = p.value("size", 0.0f);
   if (tool == kInpaint)
   {
      Scene2DNode::RemoveStroke st;
      st.size = size > 0.0f ? size : ToolBrush().size;
      for (size_t i = 0; i + 1 < points.size(); i += 2)
         st.Add(points[i], points[i + 1]);
      sRemoveQueue.push_back(st);
      RunRemove(doc);
      return step("Remove", gUndoStack.size() > undo0, "nothing was removed there");
   }
   if (tool != kBrush && tool != kEraser && tool != kMixer && tool != kSelBrush && !RetouchTool(tool))
   {
      error = "this tool is not painted with a stroke";
      return false;
   }
   BrushEngine::Brush b = ToolBrush();
   if (size > 0.0f)
      b.size = size;
   int target = 0, layer = id;
   if (tool == kSelBrush)
   {
      b.mode = p.value("subtract", false) ? BrushEngine::kErase : BrushEngine::kNormal;
      b.color[0] = b.color[1] = b.color[2] = 1.0f;
      target = 2;
      layer = -1;
   }
   if (tool == kBrush || tool == kMixer)
      std::copy(sFg, sFg + 3, b.color);
   if (tool == kColourReplace || tool == kBgErase)
   {
      float k[3] = { 0, 0, 0 };
      if (doc->Pick(points[0], points[1], k, 1, id))
         std::copy(k, k + 3, b.key);
      std::copy(sFg, sFg + 3, b.color);
   }
   if (tool == kPatternStamp)
      UsePattern(doc);
   if (tool == kClone || tool == kHeal)
   {
      const std::vector<float> src = numbers("source");
      if (src.size() != 2)
      {
         error = "source=[x,y] is where clone and heal copy from";
         return false;
      }
      b.sourceOffset[0] = src[0] - points[0];
      b.sourceOffset[1] = src[1] - points[1];
      b.sourceAnchor[0] = points[0];
      b.sourceAnchor[1] = points[1];
   }
   PushUndoCheckpoint("Stroke");
   if (!doc->BeginPaint(layer, target, b, points[0], points[1], 1.0f))
      return step("Stroke", false, doc->HistoryRefusal().empty() ? "the stroke could not be started" : doc->HistoryRefusal().c_str());
   for (size_t i = 2; i + 1 < points.size(); i += 2)
      doc->PaintTo(points[i], points[i + 1], 1.0f);
   doc->EndPaint();
   return step("Stroke", true, "");
}
}

