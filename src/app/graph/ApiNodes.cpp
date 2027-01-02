// What the node menu and the canvas do that no other command did: swap a node for another type, put one on a cable,
// show a binding in the Modulation Matrix, arm a knob to record, feed a colour from a palette, star a node type, hand a
// node to the chat, draw a material's ball and manage the Field Patcher's pages. Each calls what the menu row calls.
#include "app/graph/GroupCollapse.h"
#include "app/graph/GroupLibrary.h"
#include "app/graph/ApiRegistry.h"

#include <algorithm>
#include <cctype>
#include <map>

#include "app/AppShared.h"
#include "app/panels/FieldPatcherPanel.h"
#include "core/CliSetup.h"
#include "core/GLUtil.h"
#include "core/GestureRecorder.h"
#include "core/Modulation.h"
#include "core/Palette.h"
#include "nodes/UtilityNodes.h"
#include "platform/Platform.h"

namespace app::api
{
   namespace
   {
      std::string Small(std::string s)
      {
         for (char& c : s)
            c = (char)std::tolower((unsigned char)c);
         return s;
      }

      GraphNode* NodeOf(const json& p, const char* key, std::string& error)
      {
         const int i = ResolveNode(p.value(key, json("selected")), error);
         return i < 0 ? nullptr : FindNodeByIndex(i);
      }

      bool Old(const std::string& method, const json& params, json& out, std::string& error)
      {
         return HandleRpcCommand(method, params, out, error);
      }

      // Every saved setting of a node, by name, so a swap can carry over the ones the new type also has.
      struct SavedRead : ParamVisitor
      {
         std::map<std::string, json> values;
         void Float(const char* n, float& v) override { values[std::string("f ") + n] = v; }
         void Int(const char* n, int& v) override { values[std::string("i ") + n] = v; }
         void Bool(const char* n, bool& v) override { values[std::string("b ") + n] = v; }
         void Text(const char* n, std::string& v) override { values[std::string("s ") + n] = v; }
         void Color(const char* n, float c[3]) override { values[std::string("c ") + n] = { c[0], c[1], c[2] }; }
      };
      struct SavedWrite : ParamVisitor
      {
         const std::map<std::string, json>& values;
         std::vector<std::string> kept;
         explicit SavedWrite(const std::map<std::string, json>& v) : values(v) {}
         const json* Find(const char* type, const char* n)
         {
            const auto it = values.find(std::string(type) + n);
            if (it == values.end())
               return nullptr;
            kept.push_back(n);
            return &it->second;
         }
         void Float(const char* n, float& v) override { if (auto* j = Find("f ", n)) v = j->get<float>(); }
         void Int(const char* n, int& v) override { if (auto* j = Find("i ", n)) v = j->get<int>(); }
         void Bool(const char* n, bool& v) override { if (auto* j = Find("b ", n)) v = j->get<bool>(); }
         void Text(const char* n, std::string& v) override { if (auto* j = Find("s ", n)) v = j->get<std::string>(); }
         void Color(const char* n, float c[3]) override
         {
            if (auto* j = Find("c ", n))
               for (int k = 0; k < 3; k++)
                  c[k] = (*j)[k].get<float>();
         }
      };

      // A cable between two nodes' sockets (modulation and palette cables are their own tables).
      struct Cable
      {
         int src, output, dst, slot;
      };
      // Read from the nodes themselves, so a cable made a moment ago in the same batch counts.
      std::vector<Cable> CablesOf(int node)
      {
         std::vector<Cable> out;
         const auto add = [&](const void* from, int output, const GraphNode& to, int slot)
         {
            for (const GraphNode& g : gNodes)
               if ((const void*)g.node.get() == from && (g.index == node || to.index == node))
               {
                  out.push_back({ g.index, output, to.index, slot });
                  return;
               }
         };
         for (GraphNode& gn : gNodes)
         {
            for (int slot = 0; slot < InputCountFor(gn); slot++)
               if (ImageCable* c = CableFor(gn, slot); c != nullptr && c->IsConnected())
                  add(c->GetSource(), c->GetSourceOutput(), gn, slot);
            for (int slot = 0; slot < kMaxAudioSlots; slot++)
               if (AudioCable* c = gn.node->AudioInputSlot(slot); c != nullptr && c->IsConnected())
                  add(c->GetSource(), c->GetOutputSlot(), gn, slot);
            for (int slot = 0; slot < kMaxNoteSlots; slot++)
               if (NoteCable* c = gn.node->NoteInputSlot(slot); c != nullptr && c->IsConnected())
                  add(c->GetSource(), c->GetOutputSlot(), gn, slot);
         }
         return out;
      }

      // Runs `work` as one undo step; a failure puts the patch back.
      bool OneStep(const std::function<bool()>& work)
      {
         PushUndoCheckpoint();
         const bool outer = gSuppressUndoCheckpoints;
         gSuppressUndoCheckpoints = true;
         const bool ok = work();
         gSuppressUndoCheckpoints = outer;
         if (!ok && !outer)
         {
            json ignored;
            std::string why;
            Old("undo", json::object(), ignored, why);
         }
         return ok;
      }

      json CableList(const std::vector<Cable>& c)
      {
         json out = json::array();
         for (const Cable& k : c)
            out.push_back({ { "src", k.src }, { "output", k.output }, { "dst", k.dst }, { "slot", k.slot } });
         return out;
      }

      bool Swap(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, "node", error);
         if (gn == nullptr)
            return false;
         const int old = gn->index;
         const std::vector<Cable> cables = CablesOf(old);
         SavedRead settings;
         gn->node->VisitParams(settings);
         std::map<int, Modulation::Source> drives;   // controls of the old node that something modulates
         for (const auto& [key, source] : Modulation::Instance().Links())
            if (key.first == old)
               drives[key.second] = source;
         json at;
         if (!Old("get_node_position", { { "index", old } }, at, error))
            return false;
         return OneStep([&]
         {
            json made, ignored;
            if (!Old("add", { { "type", p["type"] }, { "x", at["x"] }, { "y", at["y"] } }, made, error))
               return false;
            const int now = made.value("index", -1);
            GraphNode* fresh = FindNodeByIndex(now);
            if (fresh == nullptr)
            {
               error = "could not make that node";
               return false;
            }
            SavedWrite write(settings.values);
            fresh->node->VisitParams(write);
            std::vector<Cable> moved, dropped;
            if (!Old("delete_node", { { "index", old } }, ignored, error))
               return false;
            for (Cable c : cables)
            {
               Cable n = c;
               if (n.src == old)
                  n.src = now;
               if (n.dst == old)
                  n.dst = now;
               std::string why;
               (ConnectNodes(n.src, n.output, n.dst, n.slot, why) ? moved : dropped).push_back(n);
            }
            RebuildAudioTopology();
            gPatchDirty = true;
            out = { { "node", now }, { "kept_settings", write.kept }, { "cables", CableList(moved) },
                    { "dropped_cables", CableList(dropped) }, { "dropped_modulations", (int)drives.size() } };
            return true;
         });
      }

      bool Insert(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, "dst", error);
         if (gn == nullptr)
            return false;
         const int dst = gn->index, slot = p.value("slot", 0);
         Cable cut{ -1, 0, dst, slot };
         for (const Cable& c : CablesOf(dst))
            if (c.dst == dst && c.slot == slot)
               cut = c;
         if (cut.src < 0)
         {
            error = "no cable goes into slot " + std::to_string(slot) + " of " + NodeTitle(*gn);
            return false;
         }
         json a, b;
         if (!Old("get_node_position", { { "index", cut.src } }, a, error) || !Old("get_node_position", { { "index", dst } }, b, error))
            return false;
         return OneStep([&]
         {
            json made, ignored;
            if (!Old("add", { { "type", p["type"] }, { "x", (a["x"].get<float>() + b["x"].get<float>()) * 0.5f },
                              { "y", (a["y"].get<float>() + b["y"].get<float>()) * 0.5f } },
                     made, error))
               return false;
            const int now = made.value("index", -1);
            const int in = p.value("into", 0), from = p.value("output", 0);
            if (!ConnectNodes(cut.src, cut.output, now, in, error) || !ConnectNodes(now, from, dst, slot, error))
               return false;
            RebuildAudioTopology();
            gPatchDirty = true;
            out = { { "node", now }, { "cables", CableList(CablesOf(now)) } };
            return true;
         });
      }

      // The param number of a control, asking for the node's controls to be drawn when they have not been yet.
      bool ControlOf(const json& p, const char* key, GraphNode*& gn, int& param, std::string& error)
      {
         gn = NodeOf(p, key, error);
         if (gn == nullptr)
            return false;
         const std::string name = p.value("key", std::string());
         param = ParamIndexOfKeyOnNode(*gn, name);
         if (param < 0)
            param = ParamIndexOfKeyOnNode(*gn, "p." + name);
         if (param >= 0)
            return true;
         gParamProbeNode = gn->index;
         error = "'" + name + "' is not a control of " + NodeTitle(*gn) + " that can be driven (get_params lists them; "
                 "a node just made needs one frame, so try again)";
         return false;
      }

      bool MatrixShow(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         int param = -1;
         if (!ControlOf(p, "dst", gn, param, error))
            return false;
         gModMatrixOpen = true;
         gModMatrixHighlightNode = gn->index;
         gModMatrixHighlightParam = param;
         gModMatrixHighlightUntil = ImGui::GetTime() + tok::motion_s_highlight;
         gModMatrixScrollPending = true;
         out = { { "open", true }, { "node", gn->index }, { "param", param } };
         return true;
      }

      bool GestureArm(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         int param = -1;
         if (!ControlOf(p, "node", gn, param, error))
            return false;
         GestureRecorder& rec = GestureRecorder::Instance();
         const std::string what = p.value("do", std::string("record"));
         if (what == "record")
         {
            PushUndoCheckpoint();
            rec.ArmParam(gn->index, param);
         }
         else
         {
            rec.CancelArm(gn->index, param);
            if (what == "stop")
               rec.StopPlayback(gn->index, param);
         }
         gPatchDirty = true;
         out = { { "armed", rec.IsArmed(gn->index, param) }, { "recording", rec.IsRecording(gn->index, param) } };
         return true;
      }

      bool PaletteColour(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, "node", error);
         if (gn == nullptr)
            return false;
         PaletteBinding& bind = PaletteBinding::Instance();
         std::vector<ColorRef> mine;
         for (const ColorRef& c : bind.FrameColors())
            if (c.nodeIndex == gn->index)
               mine.push_back(c);
         if (mine.empty())
         {
            gParamProbeNode = gn->index;
            error = NodeTitle(*gn) + " has no colour that was drawn yet; a node just made needs one frame, so try again";
            return false;
         }
         const json which = p.value("color", json(0));
         const ColorRef* ref = nullptr;
         for (const ColorRef& c : mine)
            if (which.is_string() ? c.name == which.get<std::string>() : c.colorIndex == which.get<int>())
               ref = &c;
         if (ref == nullptr)
         {
            error = "no colour " + which.dump() + "; " + NodeTitle(*gn) + " has";
            for (const ColorRef& c : mine)
               error += " " + std::to_string(c.colorIndex) + " (" + c.name + ")";
            return false;
         }
         if (!p.contains("palette"))
         {
            bind.Unbind(gn->index, ref->colorIndex);
            gPatchDirty = true;
            out = { { "color", ref->colorIndex }, { "name", ref->name }, { "bound", false } };
            return true;
         }
         GraphNode* from = NodeOf(p, "palette", error);
         if (from == nullptr)
            return false;
         auto* source = dynamic_cast<IPaletteSource*>(from->node.get());
         if (source == nullptr)
         {
            error = NodeTitle(*from) + " is not a Palette";
            return false;
         }
         const int count = std::max(1, source->SwatchCount());
         const int swatch = p.value("swatch", bind.BindingCountFrom(from->index, gn->index) % count);
         bind.Bind(gn->index, ref->colorIndex, from->index, swatch);
         gPatchDirty = true;
         out = { { "color", ref->colorIndex }, { "name", ref->name }, { "bound", true }, { "swatch", swatch }, { "swatches", count } };
         return true;
      }

      bool Favorite(const json& p, json& out, std::string& error)
      {
         const std::string type = p.value("type", std::string());
         const std::string kind = p.value("kind", std::string("node"));
         if (kind != "node")
         {
            // A sample or media file by path, a plugin by identifier, a Field preset by name.
            BrowserFavorites& f = gBrowserFavorites;
            const bool is = kind == "sample" ? f.IsFavoriteSample(type) : kind == "media" ? f.IsFavoriteMedia(type)
                            : kind == "plugin" ? f.IsFavoritePlugin(type) : f.IsFavoriteFieldPreset(type);
            const bool on = p.value("on", !is);
            if (on != is)
            {
               if (kind == "sample") f.ToggleSample(type);
               else if (kind == "media") f.ToggleMedia(type);
               else if (kind == "plugin") f.TogglePlugin(type);
               else f.ToggleFieldPreset(type);
            }
            out = { { "type", type }, { "kind", kind }, { "favorite", on } };
            return true;
         }
         json types;
         if (!Old("list_node_types", json::object(), types, error))
            return false;
         std::string name;
         for (const auto& [category, list] : types.items())
            for (const json& t : list)
               if (t.is_string() && Small(t.get<std::string>()) == Small(type))
                  name = t.get<std::string>();
         if (name.empty())
         {
            error = "unknown node type '" + type + "': list_node_types names them";
            return false;
         }
         const bool on = p.value("on", !gBrowserFavorites.IsFavoriteModule(name));
         if (on != gBrowserFavorites.IsFavoriteModule(name))
            gBrowserFavorites.ToggleModule(name);
         out = { { "type", name }, { "favorite", gBrowserFavorites.IsFavoriteModule(name) } };
         return true;
      }

      bool ChatRef(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, "node", error);
         if (gn == nullptr)
            return false;
         if (Platform::PluginModeActive() || CliSetup::Prefs().face != "chat")
         {
            error = "the panel is not in chat mode, so there is no message box to write into";
            return false;
         }
         ChatReferenceNode(gn->index);
         out = { { "referenced", gn->index } };
         return true;
      }

      // The ball the Material node draws in its own body, as a picture.
      bool MaterialPreview(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = NodeOf(p, "node", error);
         if (gn == nullptr)
            return false;
         auto* mat = dynamic_cast<MaterialNode*>(gn->node.get());
         if (mat == nullptr)
         {
            error = NodeTitle(*gn) + " is not a Material";
            return false;
         }
         const unsigned int tex = View3DPreviewBall(mat);
         GLint w = 0, h = 0, was = 0;
         glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
         glBindTexture(GL_TEXTURE_2D, tex);
         glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
         glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
         glBindTexture(GL_TEXTURE_2D, (GLuint)was);
         static unsigned int scratch = 0;
         std::vector<float> rgba;
         if (tex == 0 || w <= 0 || h <= 0 || !GLUtil::ReadTexturePixels(scratch, tex, w, h, rgba))
         {
            error = "the preview could not be drawn";
            return false;
         }
         std::vector<unsigned char> bytes(rgba.size());
         for (int y = 0; y < h; y++)   // GL keeps the bottom row first
            for (int x = 0; x < w * 4; x++)
               bytes[(size_t)y * w * 4 + x] = (unsigned char)(std::clamp(rgba[(size_t)(h - 1 - y) * w * 4 + x], 0.0f, 1.0f) * 255.0f + 0.5f);
         return PackPicture(std::move(bytes), w, h, p.value("size", 256), out, error);
      }

      bool FieldPages(const json& p, json& out, std::string& error)
      {
         const std::string what = p.value("do", std::string("list"));
         const int page = p.value("page", 0);
         if (what == "add")
            FieldPatcherPageAdd(p.value("name", std::string()), p.value("code", std::string()));
         else if (what == "rename")
         {
            if (!FieldPatcherPageRename(page, p.value("name", std::string())))
            {
               error = "rename needs page (from 1) and a name";
               return false;
            }
         }
         else if (what == "close" && !FieldPatcherPageClose(page))
         {
            error = "no page " + std::to_string(page);
            return false;
         }
         json rows = json::array();
         int n = 0;
         for (const FieldPageInfo& f : FieldPatcherPageList())
         {
            json row = { { "page", ++n }, { "name", f.name }, { "scratch", f.node == 0 } };
            if (f.node == 0)
               row["code"] = f.code;
            rows.push_back(row);
         }
         if (what != "list")
            gPatchDirty = true;
         out = { { "pages", rows } };
         return true;
      }
   }

   namespace
   {
      // The node editor must be current while a group reads or moves canvas positions.
      struct EditorScope
      {
         ed::EditorContext* previous = ed::GetCurrentEditor();
         EditorScope() { ed::SetCurrentEditor(gEditor); }
         ~EditorScope() { ed::SetCurrentEditor(previous); }
      };

      GroupNode* GroupOf(const json& p, GraphNode*& gn, std::string& error)
      {
         gn = NodeOf(p, "node", error);
         auto* group = gn != nullptr ? dynamic_cast<GroupNode*>(gn->node.get()) : nullptr;
         if (gn != nullptr && group == nullptr)
            error = "that node is not a group";
         return group;
      }

      // The menu rows "Collapse Group" and "Expand Group".
      bool FoldGroup(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         GroupNode* group = GroupOf(p, gn, error);
         if (group == nullptr)
            return false;
         const bool on = p.value("on", true);
         EditorScope editor;
         SetGroupCollapsed(*gn, group, on);
         if (group->collapsed != on)
         {
            error = "an empty group cannot be folded";
            return false;
         }
         out = { { "collapsed", group->collapsed }, { "members", gGroupMembers[group].size() } };
         return true;
      }

      // The "Save Group..." dialog.
      bool SaveGroup(const json& p, json& out, std::string& error)
      {
         GraphNode* gn = nullptr;
         if (GroupOf(p, gn, error) == nullptr)
            return false;
         const std::string name = p.value("name", std::string());
         std::string replaceId;
         for (const SavedGroup& g : ListSavedGroups())
            if (g.name == name)
               replaceId = g.id;
         if (!replaceId.empty() && !p.value("replace", false))
         {
            error = "a saved group already has that name; pass replace to save over it";
            return false;
         }
         EditorScope editor;
         std::string message;
         if (!SaveGroupToLibrary(gn->index, name, replaceId, message))
         {
            error = message;
            return false;
         }
         out = { { "message", message } };
         return true;
      }

      // The "Saved Groups" dialog: list, add, rename, delete.
      bool GroupShelf(const json& p, json& out, std::string& error)
      {
         const std::string what = p.value("do", std::string("list"));
         if (what == "list")
         {
            out["groups"] = json::array();
            for (const SavedGroup& g : ListSavedGroups())
               out["groups"].push_back({ { "name", g.name }, { "nodes", g.nodes }, { "media", g.files } });
            return true;
         }
         const std::string name = p.value("name", std::string());
         std::string id;
         for (const SavedGroup& g : ListSavedGroups())
            if (g.name == name)
               id = g.id;
         if (id.empty())
         {
            error = "no saved group has that name; do:list shows them";
            return false;
         }
         EditorScope editor;
         if (what == "add")
         {
            std::string message;
            const ImVec2 at(p.value("x", gViewCenterCanvas.x), p.value("y", gViewCenterCanvas.y));
            if (!AddSavedGroup(id, at, message))
            {
               error = message;
               return false;
            }
         }
         else if (what == "rename" && !RenameSavedGroup(id, p.value("to", std::string())))
         {
            error = "rename needs a new name in 'to'";
            return false;
         }
         else if (what == "delete" && !DeleteSavedGroup(id))
         {
            error = "could not delete it";
            return false;
         }
         out = { { "name", name } };
         return true;
      }
   }

   void DeclareNodes()
   {
      Command c;
      c = {};
      c.name = "group.fold";
      c.area = "nodes";
      c.about = "Fold a group into one box, or open it again";
      c.args = "node:node! on:bool=true {false opens it}";
      c.returns = "collapsed, members";
      c.example = R"({"node":1,"on":true})";
      c.edits = true;
      c.ownUndo = true;
      c.run = FoldGroup;
      Declare(c);

      c = {};
      c.name = "group.save";
      c.area = "nodes";
      c.about = "Keep a group and its media on this computer, to add to any patch";
      c.args = "node:node! name:text! replace:bool=false";
      c.returns = "message";
      c.example = R"({"node":1,"name":"Soft keys"})";
      c.run = SaveGroup;
      Declare(c);

      c = {};
      c.name = "group.library";
      c.area = "nodes";
      c.about = "The saved groups: list them, add one to the patch, rename or delete one";
      c.args = "do:list|add|rename|delete=list name:text to:text {the new name} x:number y:number {where an added group goes}";
      c.returns = "groups or name";
      c.example = R"({"do":"list"})";
      c.run = GroupShelf;
      Declare(c);

      c = {};
      c.name = "node.swap";
      c.area = "nodes";
      c.about = "Replace a node with another type: keeps its place, the cables that fit and the settings both share";
      c.args = "node:node! type:text!";
      c.returns = "node, kept_settings, cables, dropped_cables, dropped_modulations";
      c.example = R"({"node":1,"type":"boxblur"})";
      c.edits = true;
      c.ownUndo = true;
      c.run = Swap;
      Declare(c);

      c = {};
      c.name = "node.insert";
      c.area = "nodes";
      c.about = "Put a new node on the cable that goes into a slot";
      c.args = "dst:node! slot:int=0 type:text! into:int=0 {the new node's input} output:int=0 {its output}";
      c.returns = "node, cables";
      c.example = R"({"dst":2,"type":"gaussianblur"})";
      c.edits = true;
      c.ownUndo = true;
      c.run = Insert;
      Declare(c);

      c = {};
      c.name = "matrix.show";
      c.area = "modulation";
      c.about = "Open the Modulation Matrix and light up one driven control";
      c.args = "dst:node! key:text!";
      c.returns = "open, node, param";
      c.example = R"({"dst":1,"key":"radius"})";
      c.run = MatrixShow;
      Declare(c);

      c = {};
      c.name = "gesture.arm";
      c.area = "modulation";
      c.about = "Arm a control so the next movement is recorded, or cancel, or stop the loop";
      c.args = "node:node! key:text! do:record|cancel|stop=record";
      c.returns = "armed, recording";
      c.example = R"({"node":1,"key":"radius"})";
      c.edits = true;
      c.ownUndo = true;
      c.run = GestureArm;
      Declare(c);

      c = {};
      c.name = "palette.bind";
      c.area = "modulation";
      c.about = "Feed one of a node's colours from a Palette swatch; leave out palette to unplug it";
      c.args = "node:node! color:any=0 {its number or name} palette:node swatch:int[0,7]";
      c.returns = "color, name, bound, swatch, swatches";
      c.example = R"({"node":2,"color":0,"palette":1,"swatch":2})";
      c.edits = true;
      c.run = PaletteColour;
      Declare(c);

      c = {};
      c.name = "browser.favorite";
      c.area = "nodes";
      c.about = "Star or unstar something in the browser: a node type, or with kind= a sample or media path, plugin id or Field preset "
                "(leave out on to flip it)";
      c.args = "type:text! on:bool kind:node|sample|media|plugin|field=node";
      c.returns = "type, favorite";
      c.example = R"({"type":"LFO","on":true})";
      c.run = Favorite;
      Declare(c);

      c = {};
      c.name = "chat.reference";
      c.area = "nodes";
      c.about = "Write a node's @name into the chat's message box";
      c.args = "node:node!";
      c.returns = "referenced";
      c.example = R"({"node":1})";
      c.run = ChatRef;
      Declare(c);

      c = {};
      c.name = "material.preview";
      c.area = "materials";
      c.about = "The material on a ball, as a picture";
      c.args = "node:node! size:int[32,1024]=256";
      c.returns = "png, size, full_size";
      c.example = R"({"node":1})";
      c.cost = Cost::Render;
      c.run = MaterialPreview;
      Declare(c);

      c = {};
      c.name = "field.pages";
      c.area = "field";
      c.about = "The Field Patcher's tabs: list them, add a scratch page, rename one, or close one";
      c.args = "do:list|add|rename|close=list page:int {from 1} name:text code:text";
      c.returns = "pages: page, name, scratch, code";
      c.example = R"({"do":"add","name":"wobble","code":"P.y += 0.1\n"})";
      c.run = FieldPages;
      Declare(c);
   }
}
