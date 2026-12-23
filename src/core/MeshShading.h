#pragma once

#include <vector>

#include "Mesh.h"

namespace MeshShading
{
   // Works the normals out again from the faces: faces that meet at `degrees` or less shade as one round surface,
   // sharper edges stay sharp (Blender's Shade Smooth by Angle). Corners at one place are joined first, so a file
   // that stores every triangle on its own (STL) smooths too. No face moves; a corner on a sharp edge is doubled.
   void SmoothByAngle(Mesh& mesh, float degrees);
}
