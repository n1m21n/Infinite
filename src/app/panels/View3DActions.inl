// The 3D View's actions for agents (app/graph/ApiScene3D.cpp). Part of View3DPanel.cpp, so an action
// here is the very code its menu row, key or handle runs.

#include "app/graph/ApiRegistry.h"
#include "app/panels/View3DActions.h"

namespace app
{
namespace
{
   using json = nlohmann::json;
   using ActFn = bool (*)(Scene3DNode*&, const json&, json&, std::string&);

   namespace Agent = params::SceneAgent;
   constexpr float kToRadians = kPi / 180.0f;

   const char* KindName(Kind k)
   {
      switch (k)
      {
         case Kind::Geometry: return "shape";
         case Kind::Camera: return "camera";
         case Kind::Light: return "light";
         case Kind::Picture: return "picture";
         default: return "missing";
      }
   }

   bool ReadVec(const json& p, const char* key, float out[3])
   {
      const auto at = p.find(key);
      if (at == p.end() || !at->is_array() || at->size() != 3)
         return false;
      for (int k = 0; k < 3; k++)
      {
         if (!(*at)[k].is_number())
            return false;
         out[k] = (*at)[k].get<float>();
      }
      return true;
   }
   json Vec(const float v[3]) { return { v[0], v[1], v[2] }; }

   // The word's place in a short list, or -1 with an error that lists the choices.
   int WordIn(const std::string& word, std::initializer_list<const char*> all, const char* what, std::string& error)
   {
      int i = 0;
      std::string list;
      for (const char* one : all)
      {
         if (word == one)
            return i;
         list += (i++ > 0 ? ", " : "") + std::string(one);
      }
      error = "no " + std::string(what) + " called '" + word + "': use one of " + list;
      return -1;
   }

   int FindItemRef(Scene3DNode* scene, const json& ref, std::string& error)
   {
      if (ref.is_number_integer())
      {
         if (scene->FindItem(ref.get<int>()) != nullptr)
            return ref.get<int>();
         error = "no item " + ref.dump() + " in this scene: scene.items lists them";
         return 0;
      }
      if (!ref.is_string())
      {
         error = "an item is its id or its name";
         return 0;
      }
      const std::string name = ref.get<std::string>();
      int found = 0, count = 0;
      for (const Item& it : scene->Items())
         if (ItemName(it) == name)
         {
            found = it.id;
            count++;
         }
      if (count == 1)
         return found;
      error = count == 0 ? "no item called '" + name + "' in this scene: scene.items lists them"
                         : std::to_string(count) + " items are called '" + name + "': use the id";
      return 0;
   }

   bool ReadItems(Scene3DNode* scene, const json& refs, std::vector<int>& ids, std::string& error)
   {
      const auto put = [&ids](int id) {
         ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
         ids.push_back(id);
      };
      if (refs.is_string() && refs.get<std::string>() == "all")
      {
         for (const Item& it : scene->Items())
            put(it.id);
         return true;
      }
      const json list = refs.is_array() ? refs : json::array({ refs });
      for (const json& ref : list)
      {
         const int id = FindItemRef(scene, ref, error);
         if (id == 0)
            return false;
         put(id);
      }
      return true;
   }

   json Row(Scene3DNode* scene, const Item& it)
   {
      json row = { { "id", it.id }, { "name", ItemName(it) }, { "kind", KindName(scene->ItemKind(it)) },
                   { "pos", Vec(it.pos) }, { "rot", Vec(it.rot) }, { "scale", Vec(it.scale) } };
      if (const GraphNode* gn = FindNodeByUid(it.uid))
         row["node"] = gn->index;
      if (!it.visible) row["visible"] = false;
      if (!it.render) row["render"] = false;
      if (it.lock != 0) row["lock"] = it.lock;
      if (it.group != 0) row["group"] = it.group;
      if (it.follow != 0) row["follow"] = it.follow;
      if (it.lookAt != 0) row["look_at"] = it.lookAt;
      if (it.ikTarget != 0) row["ik_target"] = it.ikTarget;
      if (Selected(it.id)) row["selected"] = true;
      if (scene->activeCamera == it.id) row["active_camera"] = true;
      return row;
   }

   json SelectedRows(Scene3DNode* scene)
   {
      json rows = json::array();
      for (int id : sSel)
         if (const Item* it = scene->FindItem(id))
            rows.push_back({ { "id", id }, { "name", ItemName(*it) }, { "pos", Vec(it->pos) }, { "rot", Vec(it->rot) }, { "scale", Vec(it->scale) } });
      return rows;
   }

   bool NeedSelection(std::string& error, size_t least = 1)
   {
      if (sSel.size() >= least)
         return true;
      error = least == 1 ? "nothing to act on: pass items, or select some with scene.select"
                         : "this needs " + std::to_string(least) + " items, the last one leading";
      return false;
   }

   void AgentCam(Scene3DNode* scene)
   {
      ImVec2 mn = sCam.mn, mx = sCam.mx;
      if (mx.x - mn.x < 1.0f || mx.y - mn.y < 1.0f)
      {
         mn = ImVec2(0.0f, 0.0f);
         mx = ImVec2(Agent::view_w, Agent::view_h);
      }
      BuildCam(scene, mn, mx);
   }

   // A move, turn or scale with given numbers: Repeat Last and Adjust Last see it like a dragged one.
   // Snapping and proportional editing belong to the mouse, so they stand aside.
   bool NumberOp(Scene3DNode* scene, char mode, int axis, const float move[3], const float ax[3], float angle, float factor, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      const bool snap = sSet->snap, near = sSet->proportional;
      sSet->snap = sSet->proportional = false;
      BeginOp(mode, scene, ImVec2(0, 0), axis);
      const bool began = sOp.mode != 0;
      if (began)
      {
         sOp.fixed = true;
         std::copy(move, move + 3, sOp.fMove);
         std::copy(ax, ax + 3, sOp.fAxis);
         sOp.fAngle = angle;
         sOp.fFactor = factor;
         ApplyOp(scene, ImVec2(0, 0));
         ConfirmOp(scene);
      }
      sSet->snap = snap;
      sSet->proportional = near;
      if (!began)
         error = "these items are locked or hidden, so nothing moved";
      return began;
   }

   int AxisOf(const json& p, std::string& error) { return WordIn(p.value("axis", std::string("y")), { "x", "y", "z" }, "axis", error); }

   // ---------------------------------------------------------------- items and selection

   bool ActItems(Scene3DNode*& scene, const json& p, json& r, std::string&)
   {
      const std::string like = p.value("like", std::string());
      json rows = json::array();
      for (const Item& it : scene->Items())
         if (like.empty() || WildMatch(like.c_str(), ItemName(it).c_str()))
            rows.push_back(Row(scene, it));
      r["count"] = rows.size();
      r["items"] = std::move(rows);
      r["cursor"] = Vec(sSet->cursor);
      return true;
   }

   bool ActSet(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      float v[3];
      for (const char* key : { "pos", "rot", "scale" })
         if (p.contains(key) && !ReadVec(p, key, v))
         {
            error = std::string(key) + " is three numbers";
            return false;
         }
      PushUndoCheckpoint("Set items in 3D View");
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
         {
            if (ReadVec(p, "pos", v)) std::copy(v, v + 3, it->pos);
            if (ReadVec(p, "rot", v)) std::copy(v, v + 3, it->rot);
            if (ReadVec(p, "scale", v)) std::copy(v, v + 3, it->scale);
            if (ReadVec(p, "color", v)) std::copy(v, v + 3, it->color);
            it->name = p.value("name", it->name);
            it->visible = p.value("visible", it->visible);
            it->render = p.value("render", it->render);
            it->castShadow = p.value("shadow", it->castShadow);
            it->hideSelect = !p.value("selectable", !it->hideSelect);
            it->lock = p.value("lock", it->lock);
            it->passIndex = p.value("pass", it->passIndex);
            it->rayCamera = p.value("seen_by_camera", it->rayCamera);
         }
      scene->Commit();
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActSelect(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const std::string how = p.value("how", std::string("set"));
      const int which = WordIn(how, { "set", "add", "remove", "all", "none", "invert", "random", "checker", "linked", "more", "less", "parent", "child", "same_type", "pattern", "camera" }, "way to select", error);
      if (which < 0)
         return false;
      std::vector<int> ids;
      if (which <= 2)
      {
         if (!p.contains("which"))
         {
            error = "say which items: ids or names";
            return false;
         }
         if (!ReadItems(scene, p["which"], ids, error))
            return false;
         if (which == 0)
            sSel.clear();
         for (int id : ids)
         {
            sSel.erase(std::remove(sSel.begin(), sSel.end(), id), sSel.end());
            if (which != 2)
               sSel.push_back(id);
         }
      }
      else if (how == "all")
      {
         sSel.clear();
         for (const Item& it : scene->Items())
            if (Pickable(scene, it))
               sSel.push_back(it.id);
      }
      else if (how == "none") sSel.clear();
      else if (how == "invert") SelectInvert(scene);
      else if (how == "random") SelectRandom(scene, p.value("ratio", 0.5f));
      else if (how == "checker") SelectChecker(scene);
      else if (how == "linked") SelectLinked(scene);
      else if (how == "more") SelectMore(scene);
      else if (how == "less") SelectLess(scene);
      else if (how == "parent") SelectHierarchy(scene, true, p.value("extend", false));
      else if (how == "child") SelectHierarchy(scene, false, p.value("extend", false));
      else if (how == "same_type") SelectSameType(scene);
      else if (how == "camera") SelectActiveCamera(scene);
      else
      {
         std::snprintf(sPattern, sizeof(sPattern), "%s", p.value("pattern", std::string("*")).c_str());
         SelectPattern(scene);
      }
      r["items"] = SelectedRows(scene);
      return true;
   }

   // ---------------------------------------------------------------- placing

   bool ActCursor(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      float at[3];
      if (p.contains("at"))
      {
         if (!ReadVec(p, "at", at))
         {
            error = "at is three numbers";
            return false;
         }
         std::copy(at, at + 3, sSet->cursor);
      }
      else if (p.contains("to"))
      {
         const int to = WordIn(p.value("to", std::string()), { "selected", "active", "origin", "grid" }, "place", error);
         if (to < 0 || (to < 2 && !NeedSelection(error)))
            return false;
         if (to == 0) CursorToSelected(scene);
         else if (to == 1) CursorToActive(scene);
         else if (to == 2) CursorToOrigin();
         else SnapCursorToGrid();
      }
      r["cursor"] = Vec(sSet->cursor);
      return true;
   }

   bool ActSnap(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int to = WordIn(p.value("to", std::string("grid")), { "grid", "cursor", "cursor_keep", "active" }, "place", error);
      if (to < 0 || !NeedSelection(error))
         return false;
      if (to == 0) SelectionToGrid(scene);
      else if (to == 1) SelectionToCursor(scene);
      else if (to == 2) SelectionToCursorKeepOffset(scene);
      else SelectionToActive(scene);
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActMove(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      float by[3];
      const float up[3] = { 0, 1, 0 };
      if (!ReadVec(p, "by", by))
      {
         error = "by is three numbers: how far along x, y (up) and z";
         return false;
      }
      if (!NumberOp(scene, 'g', -1, by, up, 0.0f, 1.0f, error))
         return false;
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActTurn(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const float none[3] = { 0, 0, 0 };
      float axis[3] = { 0, 0, 0 };
      if (p.contains("about"))
      {
         if (!ReadVec(p, "about", axis) || Dot(axis, axis) <= 0.0f)
         {
            error = "about is a direction: three numbers, not all zero";
            return false;
         }
         Normalize(axis);
      }
      else
      {
         const int k = AxisOf(p, error);
         if (k < 0)
            return false;
         axis[k] = 1.0f;
      }
      if (!NumberOp(scene, 'r', -1, none, axis, p.value("degrees", 0.0f) * kToRadians, 1.0f, error))
         return false;
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActScale(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const float none[3] = { 0, 0, 0 }, up[3] = { 0, 1, 0 };
      const int k = p.contains("axis") ? AxisOf(p, error) : -1;
      if ((p.contains("axis") && k < 0) || !NumberOp(scene, 's', k, none, up, 0.0f, p.value("by", 1.0f), error))
         return false;
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActArrange(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int how = WordIn(p.value("how", std::string()), { "mirror", "align", "randomize", "clear_location", "clear_rotation", "clear_scale", "copy_active" }, "arrangement", error);
      if (how < 0 || !NeedSelection(error, how == 1 || how == 6 ? 2 : 1))
         return false;
      if (how <= 1)
      {
         const int k = AxisOf(p, error);
         if (k < 0)
            return false;
         if (how == 0) MirrorSelected(scene, kDisp[k]);   // the panel's axes swap y and z, both ways alike
         else AlignSelected(scene, kDisp[k]);
      }
      else if (how == 2) RandomizeTransform(scene);
      else if (how == 6) CopyTransformsFromActive(scene);
      else ClearTransform(scene, how == 3 ? ClearWhat::Location : how == 4 ? ClearWhat::Rotation : ClearWhat::Scale);
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActAim(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      float at[3];
      if (p.contains("target"))
      {
         const int id = FindItemRef(scene, p["target"], error);
         const Item* it = id != 0 ? scene->FindItem(id) : nullptr;
         if (it == nullptr)
            return false;
         scene->ItemCenter(*it, at);
      }
      else if (!ReadVec(p, "at", at))
      {
         error = "say where to aim: at (three numbers) or target (an item)";
         return false;
      }
      if (!NeedSelection(error))
         return false;
      PushUndoCheckpoint("Aim in 3D View");
      int turned = 0;
      for (int id : sSel)
         if (Item* it = scene->FindItem(id))
            turned += scene->AimAt(*it, at) ? 1 : 0;
      scene->Commit();
      if (turned == 0)
      {
         error = "only cameras and lights aim, and none of these is one";
         return false;
      }
      r["turned"] = turned;
      return true;
   }

   // ---------------------------------------------------------------- structure

   bool ActGroup(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const bool on = p.value("on", true);
      if (!NeedSelection(error, on ? 2 : 1))
         return false;
      GroupSelected(scene, on);
      if (const Item* it = scene->FindItem(sSel.back()))
         r["group"] = it->group;
      return true;
   }

   bool ActFollow(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const bool on = p.value("on", true);
      if (!NeedSelection(error, on ? 2 : 1))
         return false;
      const int lead = sSel.back();
      if (on)
         for (int id : sSel)
            if (id != lead && scene->FollowLoops(id, lead))
            {
               error = "item " + std::to_string(id) + " already leads item " + std::to_string(lead) + ", so it can't follow it";
               return false;
            }
      FollowActive(scene, !on);
      r["leader"] = on ? lead : 0;
      return true;
   }

   bool ActDuplicate(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      DuplicateSelected(scene, ImVec2(0, 0), false, p.value("linked", false));
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActCopy(Scene3DNode*& scene, const json&, json& r, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      CopyBuffer(scene);
      r["copied"] = sSel.size();
      return true;
   }

   bool ActPaste(Scene3DNode*& scene, const json&, json& r, std::string& error)
   {
      const size_t before = scene->Items().size();
      PasteBuffer(scene);
      if (scene->Items().size() == before)
      {
         error = "nothing to paste: scene.copy first";
         return false;
      }
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActDelete(Scene3DNode*& scene, const json&, json& r, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      const size_t before = scene->Items().size();
      DeleteSelected(scene);
      r["deleted"] = before - std::min(before, scene->Items().size());
      return true;
   }

   bool ActShow(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int how = WordIn(p.value("how", std::string()), { "hide", "hide_others", "all", "all_in_render", "only_type_in_render" }, "way to show", error);
      if (how < 0 || ((how < 2 || how == 4) && !NeedSelection(error)))
         return false;
      if (how == 0) HideSelected(scene);
      else if (how == 1) HideUnselected(scene);
      else if (how == 3) ShowAllInRenders(scene);
      else if (how == 4) IsolateTypeRender(scene);
      else
      {
         PushUndoCheckpoint("Show all in 3D View");
         for (const Item& it : std::vector<Item>(scene->Items().begin(), scene->Items().end()))
            if (Item* live = scene->FindItem(it.id))
               live->visible = true;
         scene->Commit();
      }
      int shown = 0;
      for (const Item& it : scene->Items())
         shown += it.visible ? 1 : 0;
      r["visible"] = shown;
      return true;
   }

   bool ActApply(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int what = WordIn(p.value("what", std::string("all")), { "location", "rotation", "scale", "all", "rotation_scale", "geometry_to_origin", "origin_to_geometry", "origin_to_cursor" }, "thing to apply", error);
      if (what < 0 || !NeedSelection(error))
         return false;
      BakeSelected(scene, what);   // the words stand in BakeWhat's order
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActShade(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int how = WordIn(p.value("how", std::string("smooth")), { "flat", "smooth", "by_angle" }, "shading", error);
      if (how < 0 || !NeedSelection(error))
         return false;
      ShadeSelected(scene, how);
      r["shaded"] = sSel.size();
      return true;
   }

   bool ActAdd(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const std::string what = p.value("what", std::string());
      const std::string path = p.value("path", std::string());
      std::vector<int> had;
      for (const Item& it : scene->Items())
         had.push_back(it.id);
      const auto place = [](const std::string& word, const char* const* names, int n) {
         for (int i = 0; i < n; i++)
         {
            const std::string name = names[i];
            if (name.size() == word.size() && std::equal(name.begin(), name.end(), word.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
               return i;
         }
         return -1;
      };
      const char* const lights[] = { "point light", "sun light", "spot light", "area light" };
      const auto shapes = GeometryNode::ShapeNames();
      int shape = -1;
      for (size_t i = 0; i < shapes.size() && shape < 0; i++)
      {
         const char* const one[] = { &shapes[i][0] };
         shape = place(what, one, 1) == 0 ? (int)i : -1;
      }
      const int light = place(what, lights, IM_ARRAYSIZE(lights));
      const int empty = place(p.value("shape", std::string("Plain Axes")), kEmptyShapes, IM_ARRAYSIZE(kEmptyShapes));
      if (what == "camera") AddCameraNow(scene);
      else if (light >= 0) AddLightNow(scene, light == 0 ? 1 : light == 1 ? 2 : light + 2);
      else if (what == "empty" && empty >= 0) AddEmptyNow(scene, empty);
      else if (what == "image" || what == "sky")
      {
         const bool sky = what == "sky";
         const uint64_t sceneUid = sSceneUid;
         PushUndoCheckpoint(sky ? "Add sky" : "Add image");
         GraphNode* made = SpawnNode(sky ? "HDRI" : "Image Source", sky ? "3D" : "Sources", 0.0f, 0.0f);
         auto* env = made != nullptr ? dynamic_cast<EnvironmentNode*>(made->node.get()) : nullptr;
         auto* img = made != nullptr ? dynamic_cast<ImageSourceNode*>(made->node.get()) : nullptr;
         if (path.empty() || (sky ? env == nullptr || !env->Load(path) : img == nullptr || !img->Load(path)))
         {
            error = path.empty() ? "path is missing: the file to open" : "could not open " + path;
            Undo();
            scene = FindScene();
            return false;
         }
         const uint64_t uid = made->uid;
         sSceneUid = sceneUid;
         scene = FindScene();
         if (sky)
            scene->worldUid = uid;
         else
         {
            const int id = scene->AddItem(uid).id;
            if (Item* it = scene->FindItem(id))
               it->render = p.value("render", false);
            sSel = { id };
         }
         scene->Commit();
      }
      else if (shape >= 0) AddPrimitiveNow(scene, shape);
      else
      {
         error = "can't add '" + what + "': use camera, point light, sun light, spot light, area light, empty, image, sky or a shape:";
         for (const auto& s : shapes)
            error += " " + std::string(s) + ",";
         error.pop_back();
         return false;
      }
      scene = FindScene();
      if (scene == nullptr)
      {
         error = "the scene is gone";
         return false;
      }
      float v[3];
      json rows = json::array();
      for (const Item& it : std::vector<Item>(scene->Items().begin(), scene->Items().end()))
      {
         if (std::find(had.begin(), had.end(), it.id) != had.end())
            continue;
         Item* live = scene->FindItem(it.id);
         if (ReadVec(p, "pos", v)) std::copy(v, v + 3, live->pos);
         if (ReadVec(p, "rot", v)) std::copy(v, v + 3, live->rot);
         if (ReadVec(p, "scale", v)) std::copy(v, v + 3, live->scale);
         live->name = p.value("name", live->name);
         rows.push_back(Row(scene, *live));
      }
      scene->Commit();
      r["added"] = std::move(rows);
      return true;
   }

   // ---------------------------------------------------------------- the view

   bool ActView(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      int side = -1, shade = -1;
      if (p.contains("side") && (side = WordIn(p.value("side", std::string()), { "right", "left", "top", "bottom", "front", "back" }, "side", error)) < 0)
         return false;
      if (p.contains("shading") && (shade = WordIn(p.value("shading", std::string()), { "wire", "solid", "final" }, "shading", error)) < 0)
         return false;
      const std::string frame = p.value("frame", std::string());
      if (!frame.empty() && WordIn(frame, { "all", "selected" }, "framing", error) < 0)
         return false;
      if (frame == "selected" && !NeedSelection(error))
         return false;
      if (p.value("camera", false) && scene->activeCamera == 0)
      {
         error = "this scene has no camera: scene.add {\"what\":\"camera\"}";
         return false;
      }
      if (side >= 0) ViewAxisNow(side);
      if (p.contains("ortho"))
      {
         sOrtho = p.value("ortho", false);
         sAutoOrtho = false;
      }
      float eye[3], at[3];
      if (ReadVec(p, "target", at))
      {
         LeaveCamera();
         std::copy(at, at + 3, sTarget);
      }
      if (ReadVec(p, "eye", eye))
      {
         LeaveCamera();
         const float d[3] = { eye[0] - sTarget[0], eye[1] - sTarget[1], eye[2] - sTarget[2] };
         const float far = std::sqrt(Dot(d, d));
         if (far <= 0.0f)
         {
            error = "eye and target are the same point";
            return false;
         }
         sDist = far;
         sEl = std::asin(std::clamp(d[1] / far, -1.0f, 1.0f));
         sAz = std::atan2(d[2], d[0]);
      }
      if (p.contains("camera") && p.value("camera", false) != sCameraView) ToggleCamera(scene);
      if (!frame.empty()) FrameItemsNow(scene, frame == "all");
      if (p.contains("local") && p.value("local", false) != !sLocal.empty()) ToggleLocal(scene);
      if (p.value("leave_local", false)) RemoveFromLocal();
      if (shade >= 0) sShading = (Scene3DNode::Shading)shade;
      sSet->xray = p.value("xray", sSet->xray);
      sSet->snap = p.value("snap", sSet->snap);
      sSet->adjustLast = p.value("adjust_last", sSet->adjustLast);
      sGrid = p.value("grid", sGrid);
      sOverlays = p.value("overlays", sOverlays);
      sLockActive = p.value("follow_active", sLockActive);
      if (p.value("camera_one_to_one", false)) sCamZoom = 1.0f;
      if (p.value("camera_one_to_one", false) || p.value("camera_center", false)) sCamPan = ImVec2(0, 0);
      if (p.value("clear_rulers", false)) sRulers.clear();
      AgentCam(scene);
      if (p.contains("clip"))
      {
         sClipArmed = false;
         sClipOn = false;
         const json& c = p["clip"];
         if (c.is_array() && c.size() == 4)
         {
            const float w = sCam.mx.x - sCam.mn.x, h = sCam.mx.y - sCam.mn.y;
            sClipOn = ClipToBox(ImVec2(sCam.mn.x + c[0].get<float>() * w, sCam.mn.y + c[1].get<float>() * h),
                                  ImVec2(sCam.mn.x + c[2].get<float>() * w, sCam.mn.y + c[3].get<float>() * h));
         }
      }
      if (p.value("camera_to_view", false))
      {
         CameraToView(scene);
         if (sPending.what != Pending::None)
            RunPending(scene);
      }
      r = { { "eye", Vec(sCam.eye) }, { "target", Vec(sTarget) }, { "ortho", sCam.ortho }, { "camera", sCameraView }, { "local", sLocal.size() }, { "clip", sClipOn } };
      return true;
   }

   bool ActPick(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      float o[3], d[3];
      if (p.contains("from") || p.contains("dir"))
      {
         if (!ReadVec(p, "from", o) || !ReadVec(p, "dir", d) || Dot(d, d) <= 0.0f)
         {
            error = "a ray needs from and dir, three numbers each";
            return false;
         }
         Normalize(d);
      }
      else
      {
         AgentCam(scene);
         MouseRay(ImVec2(sCam.mn.x + p.value("x", Agent::middle) * (sCam.mx.x - sCam.mn.x), sCam.mn.y + p.value("y", Agent::middle) * (sCam.mx.y - sCam.mn.y)), o, d);
      }
      Scene3DNode::SurfaceHit hit;
      r["hit"] = scene->RaycastSurface(o, d, [](const Item& it) { return !Shown(it); }, false, hit);
      if (!r["hit"].get<bool>())
         return true;
      r["id"] = hit.id;
      if (const Item* it = scene->FindItem(hit.id))
         r["name"] = ItemName(*it);
      r["point"] = Vec(hit.point);
      r["normal"] = Vec(hit.normal);
      r["distance"] = hit.t;
      return true;
   }

   // ---------------------------------------------------------------- scenes, modes, history

   bool ActScenes(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int what = WordIn(p.value("do", std::string("list")), { "list", "new", "duplicate", "copy", "paste", "delete", "convert", "open" }, "scene action", error);
      if (what < 0)
         return false;
      if (what == 1) AddSceneNow("", "New scene in 3D View");
      else if (what == 2) AddSceneNow(scene->SceneText(), "Duplicate scene");
      else if (what == 3) sCopiedScene = scene->SceneText();
      else if (what == 4)
      {
         if (sCopiedScene.empty())
         {
            error = "no scene was copied yet";
            return false;
         }
         AddSceneNow(sCopiedScene, "Paste scene");
      }
      else if (what == 5) DeleteScene(scene);
      else if (what == 6) ConvertScene(scene);
      json rows = json::array();
      const GraphNode* open = SceneGraphNode();
      for (const GraphNode& gn : gNodes)
         if (auto* one = dynamic_cast<Scene3DNode*>(gn.node.get()))
            rows.push_back({ { "node", gn.index }, { "title", NodeTitle(gn) }, { "items", one->Items().size() }, { "open", &gn == open } });
      r["scenes"] = std::move(rows);
      scene = FindScene();
      return true;
   }

   bool ActMode(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      const int mode = WordIn(p.value("mode", std::string("object")), { "object", "sculpt", "edit", "pose" }, "mode", error);
      if (mode < 0 || (mode > 0 && !NeedSelection(error)))
         return false;
      sSculpt.on = false;
      sEdit.on = false;
      sPose = {};
      if (mode == 1) ToggleSculpt(scene);
      else if (mode == 2) ToggleEdit(scene);
      else if (mode == 3) TogglePose(scene);
      if (sPending.what != Pending::None)
         RunPending(scene);
      const bool on = mode == 0 || (mode == 1 ? sSculpt.on : mode == 2 ? sEdit.on : sPose.on);
      if (!on)
         error = mode == 3 ? "that item has no bones" : "that item is not a shape this mode can change";
      r["mode"] = p.value("mode", std::string("object"));
      return on;
   }

   bool ActRepeat(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      const int back = p.value("back", 0);
      if (!sLast.have || (back > 0 && (size_t)back > sHistory.size()))
      {
         error = "no move, turn or scale to repeat yet";
         return false;
      }
      if (back > 0) RepeatFromHistory(scene, (size_t)back - 1);
      else RepeatLast(scene);
      r["items"] = SelectedRows(scene);
      return true;
   }

   bool ActAdjust(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      if (!AdjustLastOpen(scene))
      {
         error = "the last step was not a move, turn or scale of these items";
         return false;
      }
      ReadVec(p, "by", sLast.move);
      if (p.contains("degrees")) sLast.angle = p.value("degrees", 0.0f) * kToRadians;
      if (p.contains("factor")) sLast.factor = p.value("factor", 1.0f);
      AdjustLast(scene);
      r["items"] = SelectedRows(scene);
      return true;
   }

   // ---------------------------------------------------------------- bones

   IRigged* RigOf(Scene3DNode* scene, Item*& it, Mat4& world, std::string& error)
   {
      it = sSel.empty() ? nullptr : scene->FindItem(sSel.back());
      IRigged* model = it != nullptr ? PoseModel(*it, world) : nullptr;
      if (model == nullptr)
         error = it == nullptr ? "say which item: items" : ItemName(*it) + " has no bones";
      return model;
   }

   int BoneOf(IRigged* model, const json& ref, std::string& error)
   {
      if (ref.is_number_integer() && ref.get<int>() >= 0 && ref.get<int>() < model->JointCount())
         return ref.get<int>();
      if (ref.is_string())
         for (int j = 0; j < model->JointCount(); j++)
            if (model->JointName(j) == ref.get<std::string>())
               return j;
      error = "no bone " + ref.dump() + ": scene.bones lists them";
      return -1;
   }

   bool ActBones(Scene3DNode*& scene, const json&, json& r, std::string& error)
   {
      Item* it = nullptr;
      Mat4 world;
      IRigged* model = RigOf(scene, it, world, error);
      if (model == nullptr)
         return false;
      json rows = json::array();
      const RigPose& pose = model->Pose();
      for (int j = 0; j < model->JointCount(); j++)
      {
         json row = { { "bone", j }, { "name", model->JointName(j) }, { "parent", model->JointParent(j) } };
         float m[16], at[3];
         if (model->JointMatrix(j, m))
         {
            const float local[3] = { m[12], m[13], m[14] };
            TransformBy(world, local, at);
            row["at"] = Vec(at);
         }
         for (int s = 0; s < RigPose::kSlots; s++)
            if (pose.poseJoint[s] == j)
               row["rot"] = Vec(pose.poseRot[s]);
         rows.push_back(std::move(row));
      }
      r["bones"] = std::move(rows);
      if (pose.ikOn)
         r["ik"] = { { "bone", pose.ikJoint }, { "chain", pose.ikChain }, { "weight", pose.ikWeight }, { "target", Vec(pose.ikTarget) } };
      return true;
   }

   bool ActPose(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      Item* it = nullptr;
      Mat4 world;
      IRigged* model = RigOf(scene, it, world, error);
      if (model == nullptr)
         return false;
      // Read every bone first: a bad name leaves the pose as it was.
      std::vector<std::pair<int, json>> turns;
      const json bones = p.value("bones", json::object());
      for (const auto& [name, rot] : bones.items())
      {
         const bool number = !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
         const int j = BoneOf(model, number ? json(std::atoi(name.c_str())) : json(name), error);
         if (j < 0)
            return false;
         if (!rot.is_array() || rot.size() != 3)
         {
            error = "a bone's turn is three numbers, in degrees";
            return false;
         }
         turns.push_back({ j, rot });
      }
      RigPose next = model->Pose();
      if (p.value("reset", false))
         std::fill(next.poseJoint, next.poseJoint + RigPose::kSlots, -1);
      for (const auto& [j, rot] : turns)
      {
         int slot = -1;
         for (int s = 0; s < RigPose::kSlots && slot < 0; s++)
            slot = next.poseJoint[s] == j ? s : -1;
         for (int s = 0; s < RigPose::kSlots && slot < 0; s++)
            slot = next.poseJoint[s] < 0 ? s : -1;
         if (slot < 0)
         {
            error = "a model holds " + std::to_string(RigPose::kSlots) + " posed bones at once: reset it, or pose fewer";
            return false;
         }
         next.poseJoint[slot] = j;
         for (int k = 0; k < 3; k++)
            next.poseRot[slot][k] = rot[k].get<float>();
      }
      PushUndoCheckpoint("Pose bones");
      model->Pose() = next;
      scene->Commit();
      r["posed"] = turns.size();
      return true;
   }

   bool ActIk(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      Item* it = nullptr;
      Mat4 world;
      IRigged* model = RigOf(scene, it, world, error);
      if (model == nullptr)
         return false;
      if (p.value("clear", false))
      {
         PushUndoCheckpoint("Clear IK");
         model->Pose().ikOn = false;
         it->ikTarget = it->ikPole = 0;
         scene->Commit();
         return true;
      }
      if (!p.contains("bone"))
      {
         error = "say which bone reaches: bone";
         return false;
      }
      const int bone = BoneOf(model, p["bone"], error);
      if (bone < 0)
         return false;
      int target = 0, pole = 0;
      float at[3], local[3];
      const bool point = ReadVec(p, "at", at);
      if ((p.contains("target") && (target = FindItemRef(scene, p["target"], error)) == 0) ||
          (p.contains("pole") && (pole = FindItemRef(scene, p["pole"], error)) == 0))
         return false;
      if (target == 0 && !point)
      {
         error = "say what it reaches for: target (an item) or at (three numbers)";
         return false;
      }
      PushUndoCheckpoint("Add IK");
      RigPose& pose = model->Pose();
      pose.ikOn = true;
      pose.ikJoint = bone;
      pose.ikChain = p.value("chain", pose.ikChain);
      pose.ikWeight = p.value("weight", 1.0f);
      pose.ikPoleOn = pole != 0;
      it->ikTarget = target;
      it->ikPole = pole;
      if (target == 0)
      {
         TransformBy(Mat4::Inverse(world), at, local);
         std::copy(local, local + 3, pose.ikTarget);
      }
      scene->Commit();
      r["bone"] = bone;
      return true;
   }

   // Paints how much a bone pulls the skin, by a ball in the scene instead of a mouse brush.
   bool ActWeights(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      Item* it = nullptr;
      Mat4 world;
      IRigged* model = RigOf(scene, it, world, error);
      if (model == nullptr)
         return false;
      auto* arm = dynamic_cast<ArmatureNode*>(model);
      if (arm == nullptr || !arm->Paintable())
      {
         error = "only an Armature's skin takes painted weights";
         return false;
      }
      if (p.value("clear", false))
      {
         PushUndoCheckpoint("Clear weight paint");
         arm->ClearPaint();
         return true;
      }
      float at[3], c[3];
      const int bone = p.contains("bone") ? BoneOf(model, p["bone"], error) : -1;
      if (bone < 0 || !ReadVec(p, "at", at))
      {
         if (error.empty())
            error = "say the bone and where: bone and at";
         return false;
      }
      TransformBy(Mat4::Inverse(world), at, c);
      const float radius = p.value("radius", Agent::brush) / std::max(WorldScale(world), Agent::tiny);
      const std::vector<float>& pts = arm->PosedPoints();
      std::vector<std::pair<unsigned int, float>> hits;
      for (size_t i = 0; i + 2 < pts.size(); i += 3)
      {
         const float d = std::hypot(pts[i] - c[0], std::hypot(pts[i + 1] - c[1], pts[i + 2] - c[2]));
         if (d < radius)
         {
            const float t = 1.0f - d / radius;
            hits.push_back({ (unsigned int)(i / 3), t * t * (3.0f - 2.0f * t) * p.value("strength", 1.0f) });
         }
      }
      if (hits.empty())
      {
         error = "no skin within that ball: scene.bones says where each bone is";
         return false;
      }
      PushUndoCheckpoint("Weight paint");
      arm->Paint(hits, bone, p.value("weight", 1.0f));
      r["points"] = hits.size();
      return true;
   }

   // ---------------------------------------------------------------- sculpting

   // One brush stroke along points on the surface, in the scene's units: no window, no mouse.
   bool ActSculpt(Scene3DNode*& scene, const json& p, json& r, std::string& error)
   {
      if (!NeedSelection(error))
         return false;
      const int brush = [&] {
         std::string all;
         for (int b = 0; b < Sculpt::kBrushCount; b++)
         {
            std::string name = Sculpt::BrushName(b);
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (name == p.value("brush", std::string("draw")))
               return b;
            all += (b > 0 ? ", " : "") + name;
         }
         error = "no such brush: use one of " + all;
         return -1;
      }();
      if (brush < 0)
         return false;
      std::vector<std::array<float, 3>> path;
      for (const json& one : p.value("path", json::array()))
      {
         float v[3];
         if (!ReadVec({ { "v", one } }, "v", v))
         {
            error = "path is a list of points, three numbers each";
            return false;
         }
         path.push_back({ v[0], v[1], v[2] });
      }
      const float radius = p.value("radius", Agent::brush);
      if (path.empty() || (brush == Sculpt::kGrab && path.size() < Agent::drag_points) || radius <= 0.0f)
      {
         error = brush == Sculpt::kGrab ? "grab needs a path of two points or more: from, to" : "path needs at least one point on the surface, and radius more than 0";
         return false;
      }
      const int itemId = sSel.back();
      Mat4 world;
      const Item* it = scene->FindItem(itemId);
      SculptNode* node = it != nullptr ? SculptOf(*it, world) : nullptr;
      if (node == nullptr)
      {
         AddSculpt(scene, itemId);
         scene = FindScene();
         it = scene != nullptr ? scene->FindItem(itemId) : nullptr;
         node = it != nullptr ? SculptOf(*it, world) : nullptr;
         if (node == nullptr)
         {
            error = "that item is not a shape a brush can change";
            return false;
         }
      }
      if (p.contains("level")) node->level = std::clamp(p.value("level", 0), 0, 3);
      if (!node->Sculptable())
      {
         error = "the shape changed under its sculpt, so the brush can't work on it: undo that, or remove the Sculpt node";
         return false;
      }
      const Mat4 toMesh = Mat4::Inverse(world);
      Sculpt::Dab d;
      d.brush = brush;
      d.radius = radius / std::max(WorldScale(world), Agent::tiny);
      d.strength = p.value("strength", 0.5f);
      d.invert = p.value("invert", false);
      for (char c : p.value("mirror", std::string()))
         d.symmetry |= c == 'x' ? 1 : c == 'y' ? 2 : c == 'z' ? 4 : 0;
      const float amount = std::clamp(node->amount, 0.0f, 2.0f);
      static std::string label;
      label = std::string("Sculpt ") + Sculpt::BrushName(brush);
      PushUndoCheckpoint(label.c_str());
      node->BeginStroke();
      size_t moved = 0;
      int dabs = 0;
      if (brush == Sculpt::kGrab)
      {
         Sculpt::GrabHold hold;
         float from[3], to[3];
         TransformBy(toMesh, path.front().data(), from);
         TransformBy(toMesh, path.back().data(), to);
         std::copy(from, from + 3, d.center);
         Sculpt::GrabBegin(d, node->PointPos(), node->Topology(), node->Offsets(), hold);
         const float mv[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
         Sculpt::GrabMove(hold, mv, amount, node->Offsets());
         node->OffsetsChanged(&hold.idx);
         moved = hold.idx.size();
         dabs = 1;
      }
      else
      {
         const float step = d.radius * (brush == Sculpt::kSmooth ? 0.15f : 0.2f);   // the mouse brush's spacing
         std::set<unsigned int> all;
         std::vector<unsigned int> touched;
         const auto dab = [&](const float at[3]) {
            // The point sinks onto the surface as it is now: the nearest one of the shape.
            const std::vector<float>& pos = node->PointPos();
            float best = d.radius * d.radius;
            std::copy(at, at + 3, d.center);
            for (size_t i = 0; i + 2 < pos.size(); i += 3)
            {
               const float v[3] = { pos[i] - at[0], pos[i + 1] - at[1], pos[i + 2] - at[2] };
               if (Dot(v, v) < best)
               {
                  best = Dot(v, v);
                  std::copy(&pos[i], &pos[i] + 3, d.center);
               }
            }
            d.areaNormals = node->StrokeNormals();
            node->StrokeStep(d.center, d.dir);
            touched.clear();
            const Sculpt::Grid* grid = node->PointGrid(d.radius);
            Sculpt::Stroke(d, node->PointPos(), node->PointNrm(), node->Topology(), amount, node->Offsets(), &touched, grid);
            node->OffsetsChanged(&touched);
            all.insert(touched.begin(), touched.end());
            dabs++;
         };
         float last[3];
         TransformBy(toMesh, path.front().data(), last);
         dab(last);
         for (size_t i = 1; i < path.size(); i++)
         {
            float to[3];
            TransformBy(toMesh, path[i].data(), to);
            const float far = std::hypot(to[0] - last[0], std::hypot(to[1] - last[1], to[2] - last[2]));
            const int n = std::max(1, (int)(far / step));
            for (int s = 1; s <= n; s++)
            {
               const float f = (float)s / (float)n;
               const float at[3] = { last[0] + (to[0] - last[0]) * f, last[1] + (to[1] - last[1]) * f, last[2] + (to[2] - last[2]) * f };
               dab(at);
            }
            std::copy(to, to + 3, last);
         }
         moved = all.size();
      }
      node->EndStroke();
      r["points"] = moved;
      r["dabs"] = dabs;
      if (moved == 0)
         r["note"] = "the brush met no points: the path is off the surface, or the shape is too coarse (level 1 to 3 splits it finer)";
      return true;
   }

   struct ActEntry { const char* name; ActFn run; bool selects; };   // selects: what it picks stays picked
   constexpr ActEntry kActs[] = {
      { "scene.items", ActItems, false },     { "scene.set", ActSet, false },         { "scene.select", ActSelect, true },
      { "scene.cursor", ActCursor, false },   { "scene.snap", ActSnap, false },       { "scene.move", ActMove, false },
      { "scene.turn", ActTurn, false },       { "scene.scale", ActScale, false },     { "scene.arrange", ActArrange, false },
      { "scene.aim", ActAim, false },         { "scene.group", ActGroup, false },     { "scene.follow", ActFollow, false },
      { "scene.duplicate", ActDuplicate, false }, { "scene.copy", ActCopy, false },   { "scene.paste", ActPaste, true },
      { "scene.delete", ActDelete, false },   { "scene.show", ActShow, false },       { "scene.apply", ActApply, false },
      { "scene.shade", ActShade, false },     { "scene.add", ActAdd, true },          { "scene.view", ActView, false },
      { "scene.pick", ActPick, false },       { "scene.scenes", ActScenes, true },    { "scene.mode", ActMode, true },
      { "scene.repeat", ActRepeat, false },   { "scene.adjust", ActAdjust, false },   { "scene.bones", ActBones, false },
      { "scene.pose", ActPose, false },       { "scene.ik", ActIk, false },           { "scene.weights", ActWeights, false },
      { "mesh.sculpt", ActSculpt, false },
   };
}

unsigned int View3DLook(const nlohmann::json& p, int w, int h, std::string& error)
{
   Scene3DNode* scene = FindScene();
   if (p.contains("scene"))
   {
      const int index = api::ResolveNode(p["scene"], error);
      const GraphNode* gn = index >= 0 ? FindNodeByIndex(index) : nullptr;
      scene = gn != nullptr ? dynamic_cast<Scene3DNode*>(gn->node.get()) : nullptr;
   }
   if (scene == nullptr)
   {
      if (error.empty())
         error = "no 3D scene to look at";
      return 0;
   }
   float lo[3] = { -1, -1, -1 }, hi[3] = { 1, 1, 1 };
   bool any = false;
   std::vector<int> only;
   if (p.contains("items") && !ReadItems(scene, p["items"], only, error))
      return 0;
   for (const Item& it : scene->Items())
   {
      float a[3], b[3];
      if (!it.visible || (!only.empty() && std::find(only.begin(), only.end(), it.id) == only.end()) || !scene->ItemBounds(it.id, a, b))
         continue;
      for (int k = 0; k < 3; k++)
      {
         lo[k] = any ? std::min(lo[k], a[k]) : a[k];
         hi[k] = any ? std::max(hi[k], b[k]) : b[k];
      }
      any = true;
   }
   float target[3], size[3], eye[3];
   for (int k = 0; k < 3; k++)
   {
      target[k] = (lo[k] + hi[k]) * 0.5f;
      size[k] = (hi[k] - lo[k]) * 0.5f;
   }
   ReadVec(p, "target", target);
   const float radius = std::max(std::sqrt(Dot(size, size)), Agent::smallest), aspect = (float)w / (float)h;
   const float away = Agent::room * radius / std::sin(Agent::fov * 0.5f * kToRadians) / std::min(aspect, 1.0f);
   if (!ReadVec(p, "eye", eye))
   {
      static const float kSides[7][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0.62f, 0.45f, 0.64f } };
      const int side = WordIn(p.value("side", std::string("corner")), { "right", "left", "top", "bottom", "front", "back", "corner" }, "side", error);
      if (side < 0)
         return 0;
      for (int k = 0; k < 3; k++)
         eye[k] = target[k] + kSides[side][k] * away;
   }
   const float d[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
   const float far = std::sqrt(Dot(d, d));
   if (far <= 0.0f)
   {
      error = "eye and target are the same point";
      return 0;
   }
   const float up[3] = { 0.0f, std::fabs(d[1]) > far * 0.999f ? 0.0f : 1.0f, std::fabs(d[1]) > far * 0.999f ? -1.0f : 0.0f };
   const int shade = WordIn(p.value("shading", std::string("solid")), { "wire", "solid", "final" }, "shading", error);
   if (shade < 0)
      return 0;
   Scene3DNode::View view;
   view.view = Mat4::LookAt(eye, target, up);
   view.proj = p.value("ortho", false) ? Mat4::Orthographic(radius * Agent::room / std::min(aspect, 1.0f), aspect, -2000.0f, 2000.0f)
                                       : Mat4::Perspective(Agent::fov * kToRadians, aspect, std::max(Agent::smallest, far * Agent::smallest), far + radius * Agent::behind);
   std::copy(eye, eye + 3, view.eye);
   view.shading = (Scene3DNode::Shading)shade;
   view.grid = p.value("grid", false);
   view.gridDist = far;
   view.only = only;
   view.xray = p.value("xray", false);
   const unsigned int tex = scene->RenderView(w, h, view);
   if (tex == 0)
      error = "the scene drew nothing";
   return tex;
}

bool View3DAct(const std::string& action, const nlohmann::json& p, nlohmann::json& r, std::string& error)
{
   const auto act = std::find_if(std::begin(kActs), std::end(kActs), [&](const ActEntry& e) { return action == e.name; });
   if (act == std::end(kActs))
   {
      error = "no such 3D action: " + action;
      return false;
   }
   const uint64_t shown = sSceneUid;
   Scene3DNode* scene = nullptr;
   if (p.contains("scene"))
   {
      const int index = api::ResolveNode(p["scene"], error);
      const GraphNode* gn = index >= 0 ? FindNodeByIndex(index) : nullptr;
      scene = gn != nullptr ? dynamic_cast<Scene3DNode*>(gn->node.get()) : nullptr;
      if (scene == nullptr)
      {
         if (error.empty())
            error = "that node is not a 3D View scene: scene.scenes lists them";
         return false;
      }
      sSceneUid = gn->uid;
   }
   else
      scene = FindScene();
   if (scene == nullptr && (action == "scene.add" || action == "scene.scenes"))
   {
      if (action == "scene.scenes" && p.value("do", std::string("list")) == "list")
      {
         r["scenes"] = nlohmann::json::array();
         return true;
      }
      GraphNode* made = SpawnNode("3D View", "3D", 0.0f, 0.0f);
      scene = made != nullptr ? dynamic_cast<Scene3DNode*>(made->node.get()) : nullptr;
      if (scene != nullptr)
      {
         scene->panelOnly = true;
         scene->Commit();
         made->hiddenFromCanvas = true;
         sSceneUid = made->uid;
      }
   }
   if (scene == nullptr)
   {
      error = "this patch has no 3D scene yet: scene.add makes one";
      return false;
   }
   if (const GraphNode* gn = SceneGraphNode(); gn != nullptr && gn->uid != sLastScene)
   {
      sLastScene = gn->uid;
      sSel.clear();
      sLocal.clear();
   }
   Scene3DNode::Settings* const settings = sSet;
   sSet = &scene->settings;
   const std::vector<int> mine = sSel;
   const bool named = p.contains("items");
   std::vector<int> ids;
   bool ok = !named || ReadItems(scene, p["items"], ids, error);
   if (ok)
   {
      if (named)
         sSel = ids;
      sPending = Pending();
      AgentCam(scene);
      ok = act->run(scene, p, r, error);
      scene = FindScene();
      if (sPending.what != Pending::None && scene != nullptr)
      {
         sSet = &scene->settings;
         RunPending(scene);
         scene = FindScene();
      }
   }
   if (named && !act->selects)
      sSel = mine;
   // Work in another scene than the one on screen leaves the screen alone, unless the call was to open it.
   const bool opens = action == "scene.scenes" && p.value("do", std::string("list")) != "list";
   if (p.contains("scene") && !opens && shown != 0 && FindNodeByUid(shown) != nullptr)
      sSceneUid = shown;
   if (const GraphNode* gn = SceneGraphNode())
      sLastScene = sLastScene == gn->uid ? sLastScene : 0;
   if (scene != nullptr)
      sSel.erase(std::remove_if(sSel.begin(), sSel.end(), [&](int id) { return scene->FindItem(id) == nullptr; }), sSel.end());
   Scene3DNode* now = FindScene();
   sSet = settings == &sNoScene || now == nullptr ? &sNoScene : &now->settings;
   return ok;
}

} // namespace app
