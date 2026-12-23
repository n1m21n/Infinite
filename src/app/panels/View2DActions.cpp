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
}
