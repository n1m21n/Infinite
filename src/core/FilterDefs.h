#pragma once

#include <string>
#include <vector>

// Declarative description of one filter-node "type". FilterNode (one C++ class)
// is instantiated once per FilterDef, so adding a new effect/color-adjustment
// node is a table entry, not a new class - which is what keeps a large library
// of single-purpose effect nodes, each with its own params, maintainable.
struct FilterParamDef
{
   enum class Type
   {
      Float,
      Int,
      Bool,
      Color, // 3-component RGB
      Enum   // int, shown as a dropdown of `options`
   };

   std::string label; // shown in the params panel
   std::string uniformName; // GLSL uniform this drives
   Type type = Type::Float;
   float minVal = 0.0f;
   float maxVal = 1.0f;
   float defaultVal[3] = { 0.0f, 0.0f, 0.0f };
   std::vector<std::string> options; // Enum only

   // When non-empty, the params panel draws a section header before this
   // param - for filters (like a combined color-adjustments node) whose
   // param list is long enough that a flat list stops being readable.
   std::string sectionLabel;

   // Float params only: stored/displayed in degrees (range, default, and the
   // params-panel slider all use degrees), converted to radians only at the
   // point of GL upload (FilterNode::CookIfNeeded). The shader itself still
   // receives radians, matching the rest of the app's rotation convention.
   bool isDegrees = false;

   // Float params only: printf format of the slider value (carries the unit: "%.0f px", "%.2f rad"). Empty = "%.3f".
   // `integer` snaps the slider to whole numbers; the stored value stays a float so saved patches are unchanged.
   std::string format;
   bool integer = false;

   // Migration: when set, a patch saved before this param existed loads it at
   // legacyVal instead of defaultVal[0], so the old look is kept while new
   // nodes get the corrected default (FilterNode::BeforeLoadParams).
   bool hasLegacy = false;
   float legacyVal = 0.0f;
   // The patch revision that first saved this param (Patch::kRevision): a
   // patch the GUI saved before it loads legacyVal.
   int sinceRev = 2;
};

struct FilterDef
{
   std::string name; // node-factory key / spawn menu label
   std::string category; // "Effects", "Color" or "Compositing"
   std::string fragmentBody; // extra uniform decls + main(), appended after the shared preamble
   std::vector<FilterParamDef> params;

   // Most filters take one image. Set to 2 for filters that read a second
   // texture (uSrc2) - displacement maps, LUTs, and the like.
   int inputs = 1;

   // Optional first pass, for separable kernels. When set, FilterNode runs
   // this body (same preamble, same uniforms, uSrc = the input) into an
   // RGBA16F intermediate the size of the input, then runs fragmentBody with
   // that intermediate bound as uPass. A 2D Gaussian written as a horizontal
   // prePass plus a vertical main pass reads 2N texels instead of N².
   std::string prePassBody;

   // Two-pass blurs only. When Linear light is on and the filter's Quality
   // param is above 0 (Smooth), FilterNode first converts the input once to
   // premultiplied linear light in a float scratch, then runs prePassBody on
   // that with uConverted = 1, so the body can pair its taps through bilinear
   // filtering (exact: the data is linear and premultiplied) instead of
   // decoding and premultiplying every tap.
   bool convertFirst = false;

   // Optional body for that convert pass (same preamble and uniforms), for a
   // filter that does per-pixel work before it blurs: Bloom's bright-pass
   // runs here once per pixel instead of once per tap. Empty = plain ImgTap.
   // A filter without a Quality param converts whenever Linear light is on.
   std::string convertBody;
};

const std::vector<FilterDef>& GetFilterDefs();
// The 2D View's soft proof (View > Proof Colours / Gamut Warning): display only, never a node (FilterDefs.cpp).
const FilterDef& GetProofDef();
