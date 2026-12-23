#pragma once

#include <vector>

#include "Mesh.h"

// Works out where a camera has to be (or how far it has to zoom) for some points to sit at a given place in the frame
// and fill a given share of it. Used by Camera's "fit" (Render3DNode::ResolveCamera).
namespace CameraFit
{
   struct Want
   {
      bool zoom = false;               // false: the camera moves; true: it stays, turns and changes its lens
      float x = 0.5f, y = 0.5f;        // where the middle goes, 0..1 from the top left
      float fill = 0.8f;               // the longer side against the frame's, 1 = edge to edge
   };

   // The outermost of `count` points (`stride` floats apart), xyz each, added to `out`: enough to stand for the whole
   // cloud's outline from any side to under half a percent.
   void Outline(const float* xyz, size_t count, size_t stride, std::vector<float>& out);

   // Changes eye, view and proj. `points` are xyz in the world. False (nothing changed) with no points.
   bool Solve(const std::vector<float>& points, const Want& want, float eye[3], Mat4& view, Mat4& proj);
}
