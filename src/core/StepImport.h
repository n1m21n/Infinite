#pragma once

#include <string>
#include <vector>

#include "Platform.h"

// Reads a STEP file (.stp / .step, AP203 / AP214 / AP242) into triangles, one part per placed product, with the
// file's part names, colours and units. Our own reader: no CAD library is linked or shipped.
//
// Every edge of a solid is cut into points once and both faces beside it use those points, so a part comes out
// closed; normals are the surface's own, so a cylinder shades round at any detail and a machined edge stays sharp.
// Not read: AP242 meshes without surfaces, drawings, sketches, constraints. A face that cannot be worked out is
// left out and counted in `badFaces`.
namespace StepImport
{
   struct Part
   {
      std::string name;       // unique in the file
      bool hasColor = false;
      float color[3] = { 0.8f, 0.8f, 0.8f };  // as the file has it (screen values, like any picked colour)
      float opacity = 1.0f;
      std::vector<Platform::ModelVertex> vertices;   // metres
      std::vector<unsigned int> indices;
      std::vector<float> vertexColor;         // only when faces of the part differ in colour
   };

   struct File
   {
      std::vector<Part> parts;
      std::string unit;       // the file's length unit: "mm", "inch", ...
      float size[3] = { 0, 0, 0 };            // whole file, millimetres
      int faces = 0, badFaces = 0;
      size_t Bytes() const;
   };

   // detail 1 (coarse) to 5 (fine); 3 is about 12 degrees and 1/3000 of the file's size.
   bool Read(const std::string& text, int detail, File& out, std::string& error);
   // The same from disk, kept for the next caller with the same path and detail. nullptr on failure; the pointer
   // holds until the next call.
   const File* ReadCached(const std::string& path, int detail, std::string& error);
}
