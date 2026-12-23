// The 2D View's menus and shortcuts as commands. Layers, strokes and looks have their own ops in `view2d`.
#include "app/graph/ApiRegistry.h"
#include "app/panels/View2DActions.h"

namespace app::api
{
   void DeclareView2D()
   {
      auto add = [](const char* name, const char* about, const char* args, const char* returns, const char* example, bool edits, Run run)
      {
         Command c{ name, "view2d", about, args, returns, example, edits, Cost::Cook, std::move(run), {} };
         c.ownUndo = true;
         Declare(std::move(c));
      };
      add("view2d.actions", "Every menu row and shortcut of the 2D View that can be pressed now, by name",
          "find:text {only names holding this} layers:any {ids or names the layer rows are asked about} limit:int[1,2000]=80",
          "actions: action, shortcut, can, on; count", R"j({"find":"merge"})j", false, View2DActions);
      add("view2d.act", "Press a 2D View menu row or shortcut by name: merge, stamp, flatten, group, clip, layer via cut, canvas, guides, paths, type, snapshots, export",
          "action:text! {\"Layer > Merge Visible\", or just \"Merge Visible\"} layers:any {ids or names to act on; the user's selection otherwise} values:list {numbers its question asks for, in order} flag:bool {its question's tick} text:text {its question's text} with:text {Find and Replace: the new text} file:text {full path, for rows that open or save a file}",
          "did, changed, used, selected, layers", R"j({"action":"Merge Visible"})j", true, View2DAct);
      add("view2d.tool", "Pick a 2D View tool and use it at document pixels: blemish, flood erase, eyedropper, crop, patch, content-aware move, "
          "remove, mesh warp, distort, style pick, measure, and every brush tool as a stroke",
          "tool:text mode:text layer:any shape:int color:list from:any at:list points:list rect:list quad:list corners:list by:list source:list size:number "
          "tolerance:int subtract:bool deletePixels:bool", "tool, and what it did",
          R"j({"tool":"blemish","at":[200,150]})j", true, View2DTool);
   }
}
