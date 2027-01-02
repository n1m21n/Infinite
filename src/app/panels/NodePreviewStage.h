#pragma once
// What the node browser's preview job puts around a node so its picture shows what it does: sample content made on
// the spot (a picture, a short sound, a phrase, a model), something sensible wired into each input, and a few knobs
// turned where the resting value changes nothing. Nothing here ships as a file.
#include <string>
#include <vector>

struct GraphNode;

namespace app
{
   // Writes the sample content into `dir` (once).
   void PreviewStageAssets(const std::string& dir);
   // Wires, loads and sets up the node at `index`. `made` gets every node added for it; `standIn` the index of the
   // node whose texture the preview square should show (-1: its own).
   void PreviewStage(const std::string& dir, const std::string& stem, int index, std::vector<int>& made, int& standIn);
}
