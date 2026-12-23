// The 3D View as commands: pick, move, arrange, group, pose, sculpt and look at what stands in a scene. Every one
// runs the view's own code (app/panels/View3DActions.inl), so a menu row and a command can't drift apart.
#include "app/graph/ApiRegistry.h"
#include "app/panels/View3DActions.h"

namespace app::api
{
   void DeclareScene3D()
   {
      const std::string on = " items:any {ids or names, or \"all\"; the last one leads; what is selected unless said} scene:node {the 3D View; the open one unless said}";
      const std::string in = " scene:node {the 3D View; the open one unless said}";
      const auto add = [](const char* name, const char* area, const char* about, const std::string& args, const char* returns, const char* example, bool edits, Cost cost = Cost::Instant)
      {
         const std::string action = name;
         Command c{ name, area, about, args, returns, example, edits, cost,
                    [action](const json& p, json& r, std::string& error) { return View3DAct(action, p, r, error); }, {} };
         c.ownUndo = true;
         Declare(std::move(c));
      };

      // What is there, and which of it is meant.
      add("scene.items", "scene3d", "Every item placed in a 3D View: id, name, kind, place, lock, group, who it follows", "like:text {only names like this, * is any text}" + in,
          "items, count, cursor", R"j({"like":"Cube*"})j", false);
      add("scene.set", "scene3d", "Give items exact values in one call: place, turn, size, name, what sees them",
          "pos:list rot:list {degrees} scale:list name:text visible:bool render:bool shadow:bool selectable:bool lock:int[0,511] {bits: 0-2 place, 3-5 turn, 6-8 size} color:list pass:int seen_by_camera:bool" + on,
          "items", R"j({"items":["Cube"],"pos":[0,1,0],"rot":[0,45,0]})j", true);
      add("scene.select", "scene3d", "Select items: by name, by rule, or from what is selected now",
          "how:set|add|remove|all|none|invert|random|checker|linked|more|less|parent|child|same_type|pattern|camera=set which:any {ids or names, for set, add and remove} pattern:text {names like this, * is any text} ratio:number[0,1]=0.5 {share picked by random} extend:bool=false {parent and child: keep the old ones too}" + in,
          "items", R"j({"how":"pattern","pattern":"Cube*"})j", false);

      // Placing. The axes are the scene's own: y is up.
      add("scene.move", "scene3d", "Move items by a distance (y is up)", "by:list! {x, y, z}" + on, "items", R"j({"items":["Cube"],"by":[0,1,0]})j", true);
      add("scene.turn", "scene3d", "Turn items about the view's pivot", "degrees:number! axis:x|y|z=y about:list {any direction, in place of axis}" + on, "items",
          R"j({"items":["Cube"],"axis":"y","degrees":45})j", true);
      add("scene.scale", "scene3d", "Make items bigger or smaller about the view's pivot", "by:number! {2 is twice the size} axis:x|y|z {only along this one of its own axes}" + on, "items",
          R"j({"items":["Cube"],"by":2})j", true);
      add("scene.arrange", "scene3d", "Mirror, line up, scatter or reset items", "how:mirror|align|randomize|clear_location|clear_rotation|clear_scale|copy_active! axis:x|y|z=y" + on, "items",
          R"j({"items":"all","how":"align","axis":"y"})j", true);
      add("scene.snap", "scene3d", "Put items on the grid, on the 3D cursor or on the leading item", "to:grid|cursor|cursor_keep|active=grid {cursor_keep holds them together}" + on, "items",
          R"j({"items":["Cube"],"to":"grid"})j", true);
      add("scene.cursor", "scene3d", "Read or move the 3D cursor", "at:list to:selected|active|origin|grid" + on, "cursor", R"j({"at":[0,1,0]})j", false);
      add("scene.aim", "scene3d", "Point cameras and lights at an item or a place", "target:any {an item} at:list" + on, "turned", R"j({"items":["Camera"],"at":[0,0,0]})j", true);

      // Structure.
      add("scene.add", "scene3d", "Add a shape, camera, light, empty, picture or sky, placed and named in the same call",
          "what:text! {camera, point light, sun light, spot light, area light, empty, image, sky, or a shape such as Cube} shape:text=Plain Axes {how an empty is drawn} path:text {the file, for image and sky} name:text pos:list rot:list scale:list render:bool=false {image: show it in renders too}" + in,
          "added", R"j({"what":"Cube","pos":[0,1,0],"name":"Box"})j", true, Cost::Cook);
      add("scene.duplicate", "scene3d", "Copy items in place; the copies are selected", "linked:bool=false {share the shape with the original}" + on, "items", R"j({"items":["Cube"],"linked":true})j", true);
      add("scene.copy", "scene3d", "Copy items, for scene.paste here or in another scene", on, "copied", R"j({"items":["Cube"]})j", false);
      add("scene.paste", "scene3d", "Paste what scene.copy took", in, "items", R"j({})j", true);
      add("scene.delete", "scene3d", "Remove items from the scene", on, "deleted", R"j({"items":["Cube"]})j", true);
      add("scene.group", "scene3d", "Make items one group, or take them out of it", "on:bool=true" + on, "group", R"j({"items":"all"})j", true);
      add("scene.follow", "scene3d", "Make items follow the last one named, keeping their place (parenting)", "on:bool=true" + on, "leader", R"j({"items":["Wheel","Car"]})j", true);
      add("scene.show", "scene3d", "Hide or show items, in the view or in renders", "how:hide|hide_others|all|all_in_render|only_type_in_render!" + on, "visible",
          R"j({"items":["Cube"],"how":"hide"})j", true);
      add("scene.apply", "scene3d", "Put an item's place, turn or size into its shape, or move its origin",
          "what:location|rotation|scale|all|rotation_scale|geometry_to_origin|origin_to_geometry|origin_to_cursor=all" + on, "items", R"j({"items":["Cube"],"what":"scale"})j", true, Cost::Cook);
      add("scene.shade", "scene3d", "Shade shapes flat, smooth, or smooth with sharp edges kept", "how:flat|smooth|by_angle=smooth" + on, "shaded", R"j({"items":["Cube"],"how":"by_angle"})j", true, Cost::Cook);
      add("scene.scenes", "scene3d", "List, make, open, copy or delete 3D scenes", "do:list|new|duplicate|copy|paste|delete|convert|open=list {convert: into Render 3D nodes on the canvas}" + in,
          "scenes", R"j({"do":"list"})j", true);

      // Looking.
      add("scene.view", "scene3d", "Set how the 3D View on screen looks at the scene",
          "side:right|left|top|bottom|front|back frame:all|selected eye:list target:list ortho:bool camera:bool {through the scene's camera} camera_to_view:bool camera_center:bool camera_one_to_one:bool local:bool {only the items} leave_local:bool {take the items out of it} shading:wire|solid|final xray:bool grid:bool overlays:bool snap:bool adjust_last:bool follow_active:bool clip:any {left, top, right, bottom, 0 to 1; false ends it} clear_rulers:bool" + on,
          "eye, target, ortho, camera", R"j({"side":"top","frame":"all"})j", false);
      add("scene.pick", "scene3d", "What is under a point of the view, or along a ray, and where on it", "x:number[0,1]=0.5 y:number[0,1]=0.5 {from the top} from:list dir:list {a ray, in place of x and y}" + in,
          "hit, id, name, point, normal, distance", R"j({"from":[0,10,0],"dir":[0,-1,0]})j", false);

      // Repeating, modes.
      add("scene.repeat", "scene3d", "Do the last move, turn or scale again, on these items", "back:int[0,64]=0 {which older one: 1 is the newest in the list}" + on, "items", R"j({"items":["Cube"]})j", true);
      add("scene.adjust", "scene3d", "Correct the last move, turn or scale in place of adding another", "by:list degrees:number factor:number" + in, "items", R"j({"degrees":30})j", true);
      add("scene.mode", "scene3d", "Put the 3D View in object, sculpt, edit or pose mode", "mode:object|sculpt|edit|pose!" + on, "mode", R"j({"mode":"object"})j", false, Cost::Cook);

      // Bones.
      add("scene.bones", "animation", "A model's bones: name, parent, where each is, how it is turned", on, "bones, ik", R"j({"items":["Model"]})j", false, Cost::Cook);
      add("scene.pose", "animation", "Turn bones by name, many in one call", "bones:object! {name: [x, y, z] in degrees} reset:bool=false {let go of the old pose first}" + on, "posed",
          R"j({"items":["Model"],"bones":{"head":[0,30,0]}})j", true, Cost::Cook);
      add("scene.ik", "animation", "Make a hand or a foot reach for an item or a place (IK)",
          "bone:any target:any {an item, followed as it moves} at:list pole:any {the item a knee or elbow points to} chain:int[1,32]=2 {how many bones bend} weight:number[0,1]=1 clear:bool=false" + on, "bone",
          R"j({"items":["Model"],"bone":"hand.L","at":[0.5,1.2,0.3]})j", true, Cost::Cook);
      add("scene.weights", "animation", "Paint how much a bone pulls the skin, inside a ball", "bone:any at:list radius:number=0.25 weight:number[0,1]=1 strength:number[0,1]=1 clear:bool=false" + on, "points",
          R"j({"items":["Armature"],"bone":"arm.L","at":[0.4,1.3,0],"radius":0.2,"weight":0})j", true, Cost::Cook);
      add("mesh.sculpt", "mesh", "One brush stroke along points on a shape, in scene units",
          "path:list! {points: [[x,y,z],...]} brush:draw|smooth|grab|inflate|pinch|flatten|crease=draw radius:number=0.25 strength:number[0,1]=0.5 invert:bool=false mirror:text {any of x, y, z} level:int[0,3] {splits a coarse shape finer first}" + on,
          "points, dabs", R"j({"items":["Sphere"],"brush":"draw","path":[[0,1,0],[0.3,0.9,0]],"radius":0.3,"level":2})j", true, Cost::Cook);
   }
}
