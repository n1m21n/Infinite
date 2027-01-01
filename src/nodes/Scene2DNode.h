#pragma once
#include <future>
#include <memory>

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <iosfwd>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "INode.h"
#include "GLUtil.h"
#include "BrushEngine.h"
#include "core/SelectMaths.h"

// The 2D View's document: node outputs, fills and groups stacked into one
// picture at the document's size. A node layer only references its node (by
// uid) and places it, so the node keeps animating and is never written to; a
// deleted node leaves its layer as "source missing". No input pins: the
// layers are the inputs. Plan: internal/plans/2d-view/README.md.
class ImageCable;
class Scene2DNode : public INode
{
public:
   static INode* Create() { return new Scene2DNode(); }
   ~Scene2DNode() override;

   enum class Kind { Node = 0, Fill = 1, Group = 2, Paint = 3, Vector = 4, Text = 5, Adjust = 6 };
   static constexpr int kKindCount = 7;
   // Adjustment layers: the picture below, changed in place (masks and clip limit where).
   enum AdjType { kAdjPixelate = 0, kAdjHalftone, kAdjDither, kAdjThreshold, kAdjGradientMap, kAdjPosterize,
                  kAdjBrightness, kAdjContrast, kAdjHue, kAdjSaturation, kAdjExposure, kAdjInvert, kAdjLevels, kAdjCurves,
                  kAdjColorBalance, kAdjVibrance, kAdjSelective, kAdjMixer, kAdjBlackWhite, kAdjPhotoFilter,
                  kAdjShadowsHighlights, kAdjLookup, kAdjWhiteBalance, kAdjSplitToning, kAdjRecolour,
                  kAdjNormals, kAdjToneCompression, kAdjToneStretch, kAdjNoise, kAdjTexture, kAdjLensBlur, kAdjCount };
   // adjP layout per type (AdjParamCount): Colour Balance 9 (shadows, mids, highlights rgb, -1..1); Selective
   // Colour 36 (reds, yellows, greens, cyans, blues, magentas, whites, neutrals, blacks x CMYK, -1..1); Channel
   // Mixer 10 (rows R, G, B of R G B, then mono 0/1); Black & White 6 (reds..magentas, -2..3); Photo Filter 1
   // (keep luminosity 0/1); Shadows / Highlights 2 (shadows, highlights 0..1); White Balance 2 (temperature, tint -1..1);
   // Split Toning 5 (highlight hue deg, saturation, shadow hue deg, saturation, balance 0..1); Recolour 3 (hue deg,
   // saturation, lightness -1..1). The last three are Affinity's, measured: tools/re-survey/affinity_probe.py adjust.
   static void WhiteBalanceMatrix(float temperature, float tint, float m[9]);   // linear sRGB, row-major
   // From a picked pixel (display sRGB, with the adjustment already on it): the White Balance temperature / tint that
   // make it neutral, and Levels' or Curves' black (1), grey (2) or white (3) point set from it.
   static void WhiteBalanceFromPick(const float disp[3], float amt, float& temp, float& tint);
   // False (nothing changed) for a type other than Levels / Curves, a point other than 1..3, a sample that is not a
   // finite colour, or a grey point on a luma-only curve.
   static bool PointFromPick(int adjType, float adjAmt, float levels[4], float levelsCh[3][4], std::vector<float>& adjP,
                             std::vector<float>& curve, std::vector<float> curveCh[3], const float disp[3], int point, bool isInput = false);
   static int AdjParamCount(int type);
   static std::vector<float> AdjParamDefault(int type);
   // Hue/Saturation's six Photoshop ranges live at adjP[kHueRangeBase + range * kHueRangeStride]: hue (deg),
   // saturation, lightness (-1..1), then four bounds (deg).
   static constexpr int kHueRangeBase = 3, kHueRangeStride = 7, kHueBoundAt = 3, kHueBoundCount = 4;
   static float HueRangeWeight(const float* bounds, float deg);
   static void CanonicalHueBounds(float* bounds);
   static bool HueRangeTables(const std::vector<float>& adjP, float* out768);
   static const char* AdjGroup(int type);   // "Adjust", "Colour", "Stylize": the effect list's sections
   static const char* AdjName(int type);
   static float AdjDefault(int type);
   // A smooth curve through the points that never overshoots between them, sampled n times over 0..1.
   static void CurveLut(const std::vector<float>& pts, float* lut, int n);
   static void AdjRange(int type, float& lo, float& hi);
   static constexpr int kDrives = 4;   // Drive A..D: modulatable 0..1 knobs adjustment layers follow

   // A gradient's colour stops (fill layers, shape fills, the gradient overlay). Empty: the two colours the owner
   // already has, start to end. Otherwise 2..kMaxStops stops, sorted by t (0..1), colours in display values.
   struct GradStop
   {
      float t = 0.0f;
      float c[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      bool operator==(const GradStop& o) const { return t == o.t && std::equal(c, c + 4, o.c); }
   };
   static constexpr int kMaxStops = 8;
   static constexpr int kPickSizeMax = 101;   // the largest eyedropper average (101 by 101)
   static constexpr int kPickBoxMax = 4096;   // a far zoomed out box is capped here
   static void SortStops(std::vector<GradStop>& st);
   static void GradAt(const std::vector<GradStop>& st, const float a[4], const float b[4], float t, float out[4]);
   static void WriteStops(std::ostream& o, const std::vector<GradStop>& st);   // " n t r g b a ..."
   static void ReadStops(std::istream& s, std::vector<GradStop>& st);
   // GLSL: uniforms uStopN, uStopT[8], uStopC[8] and vec4 gradAt(float t, vec4 a, vec4 b). StopUniforms sets them,
   // each colour through `conv` (display to working space) when given.
   static const char* kStopGlsl;
   static void StopUniforms(unsigned prog, const std::vector<GradStop>& st, float (*conv)(float, bool) = nullptr, bool lin = false);

   // One vector item: a pen path, a live shape or an imported SVG. Points are
   // the layer's own box pixels, y down.
   struct Shape
   {
      enum Type { kPath = 0, kRect, kEllipse, kPolygon, kStar, kLine, kSvg, kTriangle, kTypeCount };   // appended: saved as numbers
      enum Op { kAdd = 0, kSubtract, kIntersect, kXor };
      int type = kPath;
      float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // live shapes and SVG: the box; a line: its ends
      float radius = 0.0f;                    // rectangle corners
      int sides = 5;                          // polygon and star points
      float inner = 0.5f;                     // star inner radius, fraction of the outer
      std::vector<float> pts;                 // path: per anchor x y inX inY outX outY
      bool closed = false;
      bool fillOn = true;
      float fillC[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      // 0 solid (fillC), 1 linear, 2 radial (fits the box), 3 reflected, 4 conical (sweeps round the centre from
      // fillAngle), 5 bitmap (fillImage), 6 mesh (meshC at the box's corners, blended between them)
      int fillType = 0;
      float fillAngle = 90.0f;                // linear, reflected, conical: degrees, 90 = top to bottom
      std::vector<GradStop> fillStops;        // gradient fills: 2..kMaxStops
      std::string fillImage;                  // bitmap fill: an image file
      int imageMode = 0;                      // bitmap fill: 0 stretch to the box, 1 fill (crop), 2 fit, 3 tile
      float meshC[4][4] = { { 1, 0, 0, 1 }, { 1, 1, 0, 1 }, { 0, 0, 1, 1 }, { 0, 1, 0, 1 } };   // TL, TR, BR, BL
      float noise = 0.0f;                     // 0..1: grain mixed into the fill's alpha
      float cornerR[4] = { -1, -1, -1, -1 };  // rectangle: TL, TR, BR, BL radius; -1 = `radius`
      int cornerType[4] = { 0, 0, 0, 0 };     // rectangle: 0 round, 1 straight (chamfer), 2 concave, 3 cut-out
      float miter = 10.0f;                    // miter joins: longest spike, in widths
      float dashPhase = 0.0f;                 // px the dash pattern starts into
      bool balanced = false;                  // dashes stretched so a closed outline ends on a whole dash
      int arrowS = 0, arrowE = 0;             // 0 none, 1 arrow, 2 triangle, 3 circle, 4 square, 5 bar
      float arrowSize = 3.0f;                 // arrowheads: widths
      float arrowConcave = 0.0f;              // triangle head: back pulled in (+) or out (-), whole % of its length, -50..50
      static constexpr float kArrowConcaveMax = 50.0f;   // Photoshop's Concavity field range, +-
      float taperS = 0.0f, taperE = 0.0f;     // pressure: 0..1 of the length the stroke thins over at each end
      float pressMin = 0.0f;                  // pressure: the width the tapers reach, fraction of `width`
      bool behind = false;                    // stroke drawn under the fill
      bool scaleStroke = true;                // stroke width follows the layer's scale
      float CornerR(int i) const { return cornerR[i] >= 0.0f ? cornerR[i] : radius; }
      bool strokeOn = false;
      float strokeC[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      // Gradient strokes, as the fill's: 0 solid (strokeC), 1 linear, 2 radial, 3 reflected, 4 conical, over the
      // item's box; strokeStops empty = strokeC to white.
      int strokeType = 0;
      float strokeAngle = 90.0f;
      std::vector<GradStop> strokeStops;
      float width = 4.0f;
      int cap = 0, join = 0;                  // butt/round/square, miter/round/bevel
      int align = 0;                          // centre, inside, outside
      float dash = 0.0f, gap = 0.0f;          // 0 dash = solid
      int op = kAdd;                          // with the items below it in the layer
      std::string svg;                        // kSvg: the document text
      int Anchors() const { return (int)pts.size() / 6; }
   };
   enum Fit { kFitNone = 0, kFitFit, kFitFill, kFitStretch };
   static const std::vector<std::string>& FitNames();
   static constexpr int kPassThrough = -1;   // a group's blend: its children blend straight into what is below
   enum Lock : unsigned { kLockAlpha = 1, kLockPixels = 2, kLockPosition = 4, kLockAll = 8 };

   // Layer fx (Photoshop order): drop shadow and outer glow under the pixels,
   // colour overlay and inner shadow on them, stroke on top.
   enum FxType { kFxShadow = 0, kFxInner, kFxGlow, kFxStroke, kFxOverlay, kFxInnerGlow, kFxBevel, kFxGradient, kFxSatin, kFxPattern,
                 kFxCount };
   static constexpr int kFxPatternCount = 8;   // checker, dots, lines, grid, noise, perlin, voronoi, weave
   struct Fx
   {
      bool on = false;
      float c[4] = { 0.0f, 0.0f, 0.0f, 0.75f };   // colour and its opacity (display values)
      float angle = 120.0f;   // shadows: light from this angle, degrees (Photoshop: 90 = from the top)
      float dist = 10.0f;     // shadows: offset, px
      float size = 10.0f;     // blur (shadows, glow) or width (stroke), px
      float spread = 0.0f;    // shadows and glow: 0..1, how hard the edge is
      int pos = 0;            // stroke: 0 outside, 1 inside, 2 centre
      float c2[4] = { 1.0f, 1.0f, 1.0f, 1.0f };   // bevel: shadow colour; gradient overlay: end colour; pattern: second colour
      int pattern = 0;        // pattern overlay: kFxPatternCount kinds; size is the cell, angle turns it
      int material = -1;      // bevel: -1 plain light, else the relief materials (0 plasticine, 1 metal, 2 chrome, 3 stipple)
      int blend = 0;          // per-style blend: 0 normal, 1 multiply, 2 screen, 3 overlay, 4 soft light, 5 add, 6 colour
      int style = 0;          // inner glow: 0 edge / 1 centre; bevel: 0 up / 1 down; gradient: 0 lin / 1 rad / 2 refl / 3 diam; satin: 0 norm / 1 inv
      float contour[4] = { 0.25f, 0.25f, 0.75f, 0.75f };   // shadow, glow, bevel, satin: the two inner points of a 0..1 curve
      std::vector<GradStop> stops;   // gradient overlay: more than two colours (empty: c to c2)
      bool ContourIsLinear() const { return contour[0] == contour[1] && contour[2] == contour[3]; }
   };
   static bool FxSame(const Fx& a, const Fx& b);
   static const char* FxPatternName(int p);
   static Fx FxDefault(int type);
   static const char* FxName(int type);

   // One entry in a layer's effect stack (Photoshop's smart filters): a native adjustment, or a node the stack owns
   // (kept off the canvas until "Show on canvas") that runs on the layer's picture. Runs before blend and opacity.
   struct Effect
   {
      bool on = true;
      uint64_t uid = 0;          // node effect: its node; 0 = native
      bool shown = false;        // node effect: its node is on the canvas
      bool animated = false;     // node effect that moves by itself (time, simulations): redraws every frame
      bool toMask = false;       // node effect whose picture masks the layer instead of replacing it
      std::string entry;         // node effect: the list entry it came from ("Gaussian Blur", "Remove background")
      float opacity = 1.0f;
      int blend = 0;             // 0 normal, 1 multiply, 2 screen, 3 overlay, 4 luminosity
      // Native: the same settings as an adjustment layer.
      int adjType = 0;
      float adjAmt = 0.0f;
      bool adjMap = false;
      float colorA[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      float colorB[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
      float levels[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
      float levelsCh[3][4] = { { 0, 1, 0, 1 }, { 0, 1, 0, 1 }, { 0, 1, 0, 1 } };
      std::vector<float> curve = { 0.0f, 0.0f, 1.0f, 1.0f };
      std::vector<float> curveCh[3] = { { 0, 0, 1, 1 }, { 0, 0, 1, 1 }, { 0, 0, 1, 1 } };
      std::vector<float> adjP;
      std::vector<GradStop> stops;
      std::string adjFile;
   };
   static const char* const kEffBlendNames[5];

   // ---- Styled runs and named type styles (Photoshop's Character Styles and Paragraph Styles; ported in shape from
   // PhotoCraft's text_styles.rs, Apache-2.0). A text layer's characters are cut into runs, each with its full
   // character style; the layer's own font / size / colour / bold / italic / underline / tracking fields are the
   // summary (the first run's style). A run names its character style (0 = None); the layer names its paragraph style
   // (0 = Basic Paragraph). A run's style from its styles alone is defaults <- Basic Paragraph <- paragraph style <-
   // character style; what differs from that is a local override (shown "+").
   struct RunStyle
   {
      std::string font;
      float size = 96.0f, tracking = 0.0f;
      float c[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      bool bold = false, italic = false, underline = false;
      uint32_t charStyle = 0;   // character style id, 0 = None
      // OpenType features: sorted space-separated tags turned on ("frac ss01 tnum"); "-liga" = standard ligatures off.
      std::string features;
      // Kerning: 0 metrics (the font's pairs), 1 optical, 2 off with a fixed kern of `kern` (1/1000 em) after the character.
      int kernMode = 0;
      float kern = 0.0f;
      bool caps = false;   // ALL CAPS on this run (on top of the layer's)
      bool operator==(const RunStyle& o) const
      {
         return font == o.font && size == o.size && tracking == o.tracking && std::equal(c, c + 4, o.c) && bold == o.bold &&
                italic == o.italic && underline == o.underline && charStyle == o.charStyle && features == o.features &&
                kernMode == o.kernMode && kern == o.kern && caps == o.caps;
      }
      bool Plain() const { return charStyle == 0 && features.empty() && kernMode == 0 && kern == 0.0f && !caps; }
      bool operator!=(const RunStyle& o) const { return !(*this == o); }
   };
   struct TextRun
   {
      size_t len = 0;   // UTF-8 bytes
      RunStyle st;
      bool operator==(const TextRun& o) const { return len == o.len && st == o.st; }
   };
   // Paragraph attributes a paragraph style can set (the layer's own fields).
   struct ParaStyle
   {
      int align = 0;
      float leading = 1.2f, indentL = 0.0f, indentR = 0.0f, indentFirst = 0.0f, spaceBefore = 0.0f, spaceAfter = 0.0f;
      bool operator==(const ParaStyle& o) const
      {
         return align == o.align && leading == o.leading && indentL == o.indentL && indentR == o.indentR &&
                indentFirst == o.indentFirst && spaceBefore == o.spaceBefore && spaceAfter == o.spaceAfter;
      }
   };
   // A partial attribute set: attribute name -> value as text ("size" -> "40", "color" -> "1 0 0 1", "bold" -> "1").
   using StyleAttrs = std::map<std::string, std::string>;
   struct CharStyleDef
   {
      uint32_t id = 0;   // >= 1
      std::string name;
      StyleAttrs attrs;
      bool operator==(const CharStyleDef& o) const { return id == o.id && name == o.name && attrs == o.attrs; }
   };
   struct ParaStyleDef
   {
      uint32_t id = 0;   // >= 1; Basic Paragraph is 0
      std::string name;
      StyleAttrs para, chr;   // paragraph attributes, and character attributes every run in it starts from
      bool operator==(const ParaStyleDef& o) const { return id == o.id && name == o.name && para == o.para && chr == o.chr; }
   };
   static constexpr const char* kBasicParagraph = "Basic Paragraph";
   static constexpr const char* kNoCharStyle = "None";
   struct TextStyles
   {
      std::vector<CharStyleDef> character;   // panel order ("None" is implicit and first)
      std::vector<ParaStyleDef> paragraph;   // panel order (Basic Paragraph is `basic`, listed first)
      ParaStyleDef basic = { 0, kBasicParagraph, {}, {} };
      bool operator==(const TextStyles& o) const { return character == o.character && paragraph == o.paragraph && basic == o.basic; }
      bool Empty() const { return character.empty() && paragraph.empty() && basic.para.empty() && basic.chr.empty(); }
      const CharStyleDef* Char(uint32_t id) const;
      CharStyleDef* Char(uint32_t id);
      const ParaStyleDef* Para(uint32_t id) const;   // 0 = Basic Paragraph
      ParaStyleDef* Para(uint32_t id);
      // A fresh id, or false when the stored ids use up the 32-bit id space.
      bool NextCharId(uint32_t& out) const;
      bool NextParaId(uint32_t& out) const;
      std::string UniqueName(bool paragraph, const std::string& base) const;   // "Character Style 1", ...
      ParaStyle ResolvePara(uint32_t para) const;
      // defaults <- Basic Paragraph <- paragraph style <- character style; a missing id falls back (charStyle 0).
      RunStyle ResolveChar(uint32_t para, uint32_t chr) const;
      StyleAttrs CharOverrides(const RunStyle& run, uint32_t para) const;
      StyleAttrs ParaOverrides(const ParaStyle& p, uint32_t para) const;
      // Re-resolves a run against these styles, keeping the overrides it had under `old`.
      RunStyle RestyleChar(const TextStyles& old, const RunStyle& run, uint32_t oldPara, uint32_t newPara, uint32_t newChr) const;
      ParaStyle RestylePara(const TextStyles& old, const ParaStyle& p, uint32_t oldPara, uint32_t newPara) const;
   };
   // Attribute sets: apply (false + err for an unknown name or a bad value), every attribute, and the difference.
   static bool ApplyCharAttrs(RunStyle& s, const StyleAttrs& a, std::string* err = nullptr);
   static bool ApplyParaAttrs(ParaStyle& s, const StyleAttrs& a, std::string* err = nullptr);
   static StyleAttrs CharAttrsOf(const RunStyle& s);
   static StyleAttrs ParaAttrsOf(const ParaStyle& s);
   static StyleAttrs DiffAttrs(const StyleAttrs& a, const StyleAttrs& base);
   static std::string AttrsText(const StyleAttrs& a);                  // "k=v;k=v" (escaped as one token when saved)
   static bool ParseAttrsText(const std::string& t, StyleAttrs& out);

   struct Layer
   {
      int id = 0;
      Kind kind = Kind::Node;
      int parent = 0;               // group layer id, 0 = the document
      uint64_t uid = 0;             // node layers: the canvas node
      std::string name;             // empty: the node's own name
      bool visible = true;
      int blend = 0;                // BlendModes index; kPassThrough for a group that does not isolate
      float opacity = 1.0f;         // the whole layer
      float fill = 1.0f;            // pixels only (layer fx stay at full, Block D)
      unsigned lock = 0;            // Lock bits
      int label = 0;                // colour label, 0 = none, 1..7
      bool clip = false;            // clipped to the nearest unclipped layer below
      uint64_t link = 0;            // Link Layers group, 0 = not linked; linked layers move together
      bool output = false;          // also a node output: this layer's own picture
      bool below = false;           // effect: a node layer whose first image input reads the picture under it
      bool open = true;             // a group's row is expanded in the Layers list
      // Placement, in document pixels, y down. (x, y) is where the anchor sits;
      // the anchor is a fraction of the layer's own box.
      float x = 0.0f, y = 0.0f;
      float sx = 1.0f, sy = 1.0f;
      float angle = 0.0f;           // degrees, clockwise on screen
      float ax = 0.5f, ay = 0.5f;
      bool flipX = false, flipY = false;
      float shear = 0.0f;           // degrees, x leans with y in the layer's own box (2D layers only)
      int fit = kFitFit;            // node layers: how the node's picture is sized before the transform
      bool nearest = false;         // node layers: sampling
      // Layer crop, in the layer's own box pixels, from each side.
      bool cropOn = false;
      float crop[4] = { 0, 0, 0, 0 };   // left, top, right, bottom
      // Node mask: another node's picture shows or hides this layer, live.
      uint64_t maskUid = 0;
      bool maskOn = true, maskInvert = false;
      int maskChannel = 0;          // 0 luminance, 1 alpha
      float maskDensity = 1.0f;
      // Fill layers.
      int fillType = 0;             // 0 solid, 1 linear, 2 radial, 3 reflected, 4 diamond, 5 conical, 6 bitmap
      float fillNoise = 0.0f;       // grain: each pixel keeps a random share of the fill's alpha, 0..1
      std::string fillImage;        // bitmap: picture file, stretched over the document
      float colorA[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
      float colorB[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      float fillAngle = 90.0f;      // linear: degrees, 90 = top to bottom
      // Gradient Fill Scale (1 = the box's chord along the angle) and Offset (the centre moved by this share of the box,
      // x right, y down), as Photoshop's Gradient Fill dialog.
      float fillScale = 1.0f;
      float fillOff[2] = { 0.0f, 0.0f };
      std::vector<GradStop> stops;  // gradients with more than two colours (empty: colorA to colorB)
      // Adjustment layers. adjDrive 1..4 moves the amount from adjAmt to adjTo with Drive A..D.
      // adjMap: after the effect, dark to colorA, light to colorB.
      int adjType = 0;
      float adjAmt = 16.0f, adjTo = 16.0f;
      int adjDrive = 0;
      bool adjMap = false;
      bool adjDither = false;   // gradient map: half a level of noise breaks up banding (PhotoCraft dither)
      // Levels (amount = gamma): input black, input white, output black, output white, 0..1.
      float levels[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
      // Curves (amount = strength): x, y pairs in 0..1, sorted by x, ends included.
      std::vector<float> curve = { 0.0f, 0.0f, 1.0f, 1.0f };
      // Per channel R, G, B on top of the master: levels (in black, in white, out black, out white) and curves.
      float levelsCh[3][4] = { { 0, 1, 0, 1 }, { 0, 1, 0, 1 }, { 0, 1, 0, 1 } };
      std::vector<float> curveCh[3] = { { 0, 0, 1, 1 }, { 0, 0, 1, 1 }, { 0, 0, 1, 1 } };
      std::vector<float> adjP;          // the new adjustments' settings (AdjParamCount)
      std::string adjFile;              // Colour Lookup: the .cube file
      // Effect stack and its mask (a node's picture: white keeps the effects, black shows the layer as it was).
      std::vector<Effect> effects;
      uint64_t effMaskUid = 0;
      bool HasEffects() const
      {
         if (kind == Kind::Adjust)
            return false;
         for (const Effect& e : effects)
            if (e.on)
               return true;
         return false;
      }
      // Paint layers: the surface's size and its tiles (TileStore keys, row
      // major from the bottom row, kTile px square).
      int pw = 0, ph = 0;
      std::vector<std::string> tiles;
      // Relief (paint layers): alpha is height, lit by a light that turns. reliefMat: 0 plasticine, 1 metal,
      // 2 chrome, 3 ink stipple. reliefLight: degrees the light comes from (90 = top); reliefElev: its height,
      // degrees; reliefDepth: px of height at full alpha.
      bool relief = false;
      int reliefMat = 0;
      float reliefLight = 120.0f, reliefElev = 40.0f, reliefDepth = 20.0f;
      // Pixel mask (any layer but a group): grey, white shows. Sized to the layer's box.
      bool pmaskOn = true;
      int mw = 0, mh = 0;
      std::vector<std::string> mtiles;
      bool HasPixelMask() const { return mw > 0 && mh > 0; }
      // Filter mask (a layer with an effect stack): grey at document size, white keeps the effects, black shows the
      // layer as it was. Painted as target 3; applies on top of the node Mask-from when both are set.
      int fmw = 0, fmh = 0;
      std::vector<std::string> fmtiles;
      bool HasFilterMask() const { return fmw > 0 && fmh > 0; }
      // Node layers with a 3D object: a painted skin laid over its surface by UV (pw x ph, same tiles).
      // skinMirror: bit 0/1/2 mirror strokes across the object's X / Y / Z.
      bool HasSkin() const { return kind == Kind::Node && pw > 0 && ph > 0 && !tiles.empty(); }
      int skinMirror = 0;
      // Vector layers: items bottom to top; pw/ph hold the box size.
      std::vector<Shape> shapes;
      // Vector mask (any layer but a group): inside the items shows. No items shows all.
      bool hasVMask = false, vmaskOn = true, vmaskInvert = false;
      float vmaskFeather = 0.0f;              // Gaussian sigma, px (Photoshop's mask Feather)
      float vmaskDensity = 1.0f;              // 0..1: beyond the path the layer shows at 1 - density (Photoshop's Density)
      // Vector layers, a soft shape (PhotoCraft soft_shape_tests): the items' own path is the fill's vector mask, so
      // Feather (Gaussian sigma, px) and Density (beyond the path the fill shows at 1 - density) soften the fill only;
      // strokes stay crisp on top.
      float shapeFeather = 0.0f, shapeDensity = 1.0f;
      bool SoftShape() const { return shapeFeather > 0.25f || shapeDensity < 1.0f; }
      std::vector<Shape> vmask;
      // Text layers. boxW 0 = point text (no wrap); else wraps at boxW px.
      std::string text, font;
      float fontSize = 96.0f, leading = 1.2f, tracking = 0.0f;
      int align = 0;                // left, centre, right, justified
      bool bold = false, italic = false, underline = false, caps = false;   // text style; caps = ALL CAPS
      float textC[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      float boxW = 0.0f;
      // Character: strike, highlight band, super/subscript (0 none, 1 super, 2 sub), baseline shift (px, up),
      // pair kerning, width and height scale.
      bool strike = false, highlight = false, kerning = true;
      float highlightC[4] = { 1.0f, 0.9f, 0.2f, 1.0f };
      int script = 0;
      float baseShift = 0.0f, textSX = 1.0f, textSY = 1.0f;
      // Line colours (own = not the text colour), no break (never wraps), horizontal offset (px),
      // optical alignment (leading punctuation hangs), OpenType language tag, outline (centred, px).
      bool ulOwn = false, stOwn = false, noBreak = false, optical = false, outline = false;
      float ulC[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, stC[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      float offsetX = 0.0f, outlineW = 2.0f;
      // Type anti-alias (Photoshop's Type > Anti-Alias): how the glyph edges are shaded. See TypeAALabel.
      int typeAA = 0;
      float outlineC[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      std::string lang;
      // Styled runs (see RunStyle): cover the text exactly, in order. runText / runSummary are what the runs were last
      // synced against (not saved): a text or summary-field edit since then is folded in by SyncTextRuns.
      std::vector<TextRun> runs;
      std::string runText;
      RunStyle runSummary;
      uint32_t paraStyle = 0;   // paragraph style id, 0 = Basic Paragraph
      // Paragraph (a new line starts one; box text): indents and spacing, px.
      float indentL = 0.0f, indentR = 0.0f, indentFirst = 0.0f, spaceBefore = 0.0f, spaceAfter = 0.0f;
      // Type on a path (1) or inside one (2, area type); 0 = point or box text. typePath is the text's own px about its
      // anchor (x right, y down); pathOffset the start point, a fraction of the path; pathFlip runs it the other way.
      // vertical: the letters stack in columns, right to left (Photoshop's Vertical Type).
      int typeMode = 0;
      std::vector<Shape> typePath;
      float pathOffset = 0.0f;
      bool pathFlip = false, vertical = false;
      // Where type on an open path stops, a fraction of the path; < 0 = the path's end (files without it load so).
      float pathEnd = -1.0f;
      // Warp Text (and a paint layer's Warp style): 0 none, see WarpStyleName; bend and distortions -100 .. 100.
      int warpStyle = 0;
      float warpBend = 50.0f, warpH = 0.0f, warpV = 0.0f;
      bool warpVert = false;
      // 3D (After Effects model): the layer is a card the comp camera sees.
      // angle is the Z rotation; x, y place the anchor as in 2D, z pushes it away.
      bool is3d = false;
      float z = 0.0f, az = 0.0f;              // depth and anchor depth, px
      float rx = 0.0f, ry = 0.0f;             // X and Y rotation, degrees
      float sz = 1.0f;                        // depth scale of a 3D object (on top of its width and height scale)
      float orient[3] = { 0.0f, 0.0f, 0.0f }; // orientation X Y Z, degrees, under the rotations
      bool collapse = false;                  // a pass-through group: its 3D layers sort with the outside
      // Distort: each corner (top left, top right, bottom right, bottom left) moved by dx, dy px.
      bool warpOn = false;
      float warp[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
      Fx fx[kFxCount] = { FxDefault(0), FxDefault(1), FxDefault(2), FxDefault(3), FxDefault(4), FxDefault(5), FxDefault(6), FxDefault(7),
                          FxDefault(8), FxDefault(9) };
      std::vector<std::pair<int, Fx>> fxMore;   // more of one kind (two strokes, three shadows): type and settings, drawn in order
      // Blend if (grey): this layer's and the underlying picture's black lo/hi and white lo/hi, 0..1.
      float bifT[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
      float bifU[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
      float blendGamma = 2.2f;      // the gamma the layer blends at (2.2 = the document's own)
      int aaMode = 0;               // 0 default, 1 on, 2 off (hard edges: shapes, text, nearest sampling)
      bool noExport = false;        // drawn in the view, left out of exported pictures and layered files
      bool AnyFx() const
      {
         for (const Fx& f : fx)
            if (f.on)
               return true;
         for (const auto& m : fxMore)
            if (m.second.on)
               return true;
         return false;
      }
      bool HasBlendIf() const
      {
         return bifT[0] > 0.0f || bifT[1] > 0.0f || bifT[2] < 1.0f || bifT[3] < 1.0f || bifU[0] > 0.0f || bifU[1] > 0.0f ||
                bifU[2] < 1.0f || bifU[3] < 1.0f;
      }
   };

   // Motion-first layers: a layer number that a modulator, expression, recorded gesture or MSEG can drive. A
   // field gets a slot (its param index on this node) the first time it is bound; slots save with the document,
   // so a binding keeps pointing at the same layer number across saves and undo.
   enum LayerField { kLfOpacity = 0, kLfFill, kLfX, kLfY, kLfScaleX, kLfScaleY, kLfAngle, kLfZ, kLfRotX, kLfRotY,
                     kLfAdjust, kLfFontSize, kLfTracking, kLfLeading, kLfMaskDensity, kLfFillAngle, kLfFxBase,
                     kLfFxFields = 4, kLfCount = kLfFxBase + kFxCount * kLfFxFields };   // per fx: size, distance, angle, opacity
   struct ModSlot { int layer = 0, field = 0, slot = 0; };
   static constexpr int kSlotBase = 8, kSlotMax = 399;   // param indices (Drive A..D 0..3, brush 4..7; discrete params start at 400)

   struct Document
   {
      int w = 1920, h = 1080;
      float dpi = 72.0f;            // resolution: pixels per inch (print size = pixels / dpi)
      int background = 0;           // 0 white, 1 black, 2 colour, 3 transparent
      float bgColor[3] = { 1.0f, 1.0f, 1.0f };
      bool ratioLock = false;
      bool rulers = false, grid = false, snap = true, guidesOn = true;
      float gridSize = 100.0f;
      int gridSubdiv = 4;
      std::vector<float> guidesX, guidesY;   // document pixels
      bool guidesLocked = false;             // View > Guides > Lock Guides: guides cannot be dragged
      float fps = 60.0f, seconds = 10.0f;    // Render Animation
      bool linear = true, headroom = true;   // composite in linear light, light above 1.0 survives
      // Adjustment layers keep the transparency under them, and blurs ignore the colour of empty pixels. Off for
      // documents saved before the fix, so they keep their look.
      bool adjFix = true;
      uint64_t camUid = 0;                   // a Camera node for 3D layers; 0 = the default 50 mm camera
      int symmetry = 0;                      // painting: 0 off, 1 left-right, 2 top-bottom, 3 both, 4 radial
      int symN = 6;                          // radial copies
      uint64_t brushSrc[3] = { 0, 0, 0 };    // canvas nodes feeding the brush: tip, grain, colour (0 = built in)
      bool brushLive = false;                // sources follow the node mid-stroke; off = frozen when the stroke starts
      std::vector<ModSlot> slots;            // bound layer numbers (motion-first layers)
      TextStyles textStyles;                 // named character and paragraph styles
      std::string name;                      // the document's own name (empty: "Document N" in the picker)
   };

   // Set once by the app: the live node for a uid, nullptr when it is gone.
   static std::function<INode*(uint64_t)> ResolveUid;
   // A node's viewport orbit (azimuth, elevation in degrees), so a 3D object layer is seen as its node card shows it.
   static std::function<bool(uint64_t, float&, float&)> NodeViewOf;
   // The first image input of the node with this uid (the app knows every node's cables), for effect layers.
   static std::function<ImageCable*(uint64_t)> ImageInputOf;
   bool CanTakeBelow(const Layer& l) const { return l.kind == Kind::Node && l.uid != 0 && ImageInputOf && ImageInputOf(l.uid) != nullptr; }

   // The model. Edits go through these so the saved text follows.
   std::vector<Layer>& Layers()
   {
      if (mTextRev != mParsedRev)
         Parse();
      return mLayers;
   }
   Document& Doc()
   {
      if (mTextRev != mParsedRev)
         Parse();
      return mDoc;
   }
   Layer* FindLayer(int id);
   // A layer's own locks with every enclosing group's: a locked group locks what is inside (Photoshop).
   unsigned EffectiveLock(const Layer& l)
   {
      unsigned lock = l.lock;
      for (int p = l.parent, guard = 0; p != 0 && guard < 64; guard++)
      {
         const Layer* g = FindLayer(p);
         if (g == nullptr)
            break;
         lock |= g->lock;
         p = g->parent;
      }
      return lock;
   }
   static const char* LayerFieldName(int field);           // "Opacity", "Shadow size"
   static float* LayerFieldPtr(Layer& l, int field);
   static bool LayerFieldApplies(const Layer& l, int field); // the field means something on this layer kind
   void LayerFieldRange(const Layer& l, int field, float& lo, float& hi);
   // The param index a layer number is bound through; -1 when it has none (make: give it one).
   int SlotFor(int layer, int field, bool make);
   // A new layer above `above` (0: top of the document), inside the same parent.
   Layer& AddLayer(Kind kind, uint64_t uid, int above = 0);
   // The colours a new adjustment starts with: Photo Filter opens on Photoshop's Warming Filter (85), not on black.
   static void StartColours(Layer& l);
   void RemoveLayer(int id, bool settleClips = true);   // a group takes its children with it; false: a scratch layer goes
   void Commit();                    // call after changing a Layer or the Document

   // Tree helpers. Order in Layers() is bottom to top; children follow the
   // same order among themselves.
   std::vector<int> ChildrenOf(int parent);
   bool IsInside(int id, int group);   // id is group or sits somewhere under it
   int Depth(int id);
   // Moves `id` to sit just above `target` (or below when `below`), taking
   // target's parent; into = put it inside the group `target` at the top.
   void MoveLayer(int id, int target, bool below, bool into = false, bool settleClips = true);
   int GroupLayers(const std::vector<int>& ids);   // returns the new group's id
   // Group nesting cap (PhotoCraft MAX_GROUP_DEPTH): no layer sits inside more than kMaxGroupDepth groups. Grouping that
   // would pass it is refused (0, no edit), a move that would is ignored, and a new or pasted group goes beside the
   // enclosing group instead. The tree walks above stop at 64 hops, so the cap stays well under them.
   static constexpr int kMaxGroupDepth = 32;
   int GroupHeight(int id);                    // nested group levels from id down: a leaf 0, a group 1 + its deepest child
   int MaxGroupDepth();                        // the document's deepest chain of groups
   bool CanGroup(const std::vector<int>& ids); // GroupLayers(ids) stays within the cap
   // Group from Layers with the dialog's options (PhotoCraft group_options): name (empty keeps "Group N"), colour label
   // (0 = No Color, which leaves the layers' own colours), blend (BlendModes index or kPassThrough) and opacity 0..1.
   // labelLayers: the colour also labels every layer in it (Ctrl+G with a colour). The group starts collapsed.
   struct GroupOptions { std::string name; int label = 0; int blend = kPassThrough; float opacity = 1.0f; bool labelLayers = false; };
   int GroupLayersWith(const std::vector<int>& ids, const GroupOptions& o);
   void Ungroup(int group);
   int Duplicate(int id);
   // Photoshop's Layers panel option Add "copy" to Copied Layers and Groups: off, a duplicate keeps its name.
   // An app preference (every document), not saved in a file.
   static inline bool sCopySuffix = true;
   // Layers panel option Use Default Masks on Fill Layers (Photoshop, on by default): a new fill layer starts with a
   // white (all shown) layer mask. An app preference, like sCopySuffix.
   static inline bool sDefaultFillMasks = true;
   // Gradient fill layout (PhotoCraft compose fill_layout.rs gradient_layout): a Linear or Reflected gradient's end
   // points truncate to whole pixels of the w x h box, as Photoshop's do, and the angle, scale and offset that draw
   // between the snapped points come back. Other styles (reflected = false and linear = false) and bad input pass.
   static void GradientLayout(bool linear, bool reflected, float& angle, float& scale, float& ox, float& oy, int w, int h);
   // Link Layers (PhotoCraft layer.linkLayers): want 1 puts `ids` in one fresh group, 0 unlinks them, -1 toggles
   // (unlinks when they already share one group, or when there is only one). A group left with one member is dropped.
   // Returns whether `ids` end up linked; *changed says whether anything moved (a repeat is no edit at all).
   bool LinkLayers(const std::vector<int>& ids, int want = -1, bool* changed = nullptr);
   // Every layer that shares a link group with one of `ids`, in stack order (bottom first); empty when none is linked.
   std::vector<int> LinkedWith(const std::vector<int>& ids);
   // A group id no layer uses: the largest + 1, or the lowest free one when that would pass the top of the range.
   uint64_t UnusedLinkGroup();
   // After several layers were duplicated at once (pairs original, copy): copies of one group are linked to each other
   // under a fresh group, a lone copy is unlinked. A single duplicate keeps its original's group (Duplicate copies it).
   void RelinkCopies(const std::vector<std::pair<int, int>>& copies);
   // Copy and paste: the layers (with everything inside a copied group) as a free-standing list, and back in
   // with fresh ids above `above` (0: the top), nudged by (dx, dy). Returns the new top-level ids.
   std::vector<Layer> CopyLayers(const std::vector<int>& ids);
   std::vector<int> PasteLayers(const std::vector<Layer>& clip, int above, float dx, float dy);
   // Copy to another document (PhotoCraft layer.copyToDocument): `ids`, with everything inside copied groups, from
   // `src` into this document above `above` (0: the top), in one edit and at the same canvas place; `src` is untouched.
   // Each source link group becomes a fresh group here, so copies never join a group this document already has. A
   // run's character style and a paragraph style map to this document's style of the same name, or are added (fresh
   // id) when it has none; type keeps its pixel size. Refused (empty, *err says "deeper than", nothing copied) when a
   // copied group would nest past kMaxGroupDepth. Returns the new top-level ids, bottom first.
   std::vector<int> CopyLayersFrom(Scene2DNode& src, const std::vector<int>& ids, int above, std::string* err = nullptr);
   // CopyLayersFrom's mapping for a clip taken from another document (whose styles were `from`): fresh link groups,
   // styles by name. Paste between documents runs it before PasteLayers.
   void AdoptLayers(std::vector<Layer>& clip, const TextStyles& from);
   // Duplicate Layers > Document: New (PhotoCraft layer.duplicate document "new"): this (new) document takes the
   // source's size, resolution, colour settings and Basic Paragraph, and copies of `ids` in their order. name renames
   // the copy when one top-level layer is copied; docName names the document. Returns the new top-level ids.
   std::vector<int> TakeLayersAsNewDocument(Scene2DNode& src, const std::vector<int>& ids, const std::string& name,
                                            const std::string& docName);
   // Select and Mask > Output To New Document (withMask false: the refined edge baked into a paint layer's alpha) or New
   // Document with Layer Mask: a copy of the source layer, refined by the source's selection, into this new document
   // at the source's size and resolution. No selection here; the source keeps its layers and selection.
   int RefineIntoNewDocument(Scene2DNode& src, int layerId, bool withMask);

   // The layer's own box before the transform (node: after Fit), in pixels.
   bool LayerBox(const Layer& l, float& w, float& h);
   // Box-pixel -> document-pixel affine, row-major 2x3: x' = m0 x + m1 y + m2, y' = m3 x + m4 y + m5.
   void LayerMatrix(const Layer& l, float m[6]);
   // Box-pixel -> document-pixel homography, row-major 3x3 (3D cards and distort
   // make it projective). False when the card is edge-on or behind the camera.
   bool LayerHomography(const Layer& l, float h[9]);
   // The comp camera: zoom (px), position, and its right/down/forward rows.
   struct CompCam
   {
      float zoom = 1.0f;
      float pos[3] = { 0, 0, 0 };
      float rot[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
      float az = 0.0f, el = 0.0f;   // the orbit, degrees (geometry cards turn with it)
   };
   CompCam Camera();
   // A 3D layer's depth from the camera at its box centre (sort key, far first).
   float CardDepth(const Layer& l);
   // A world point (document px, z away from the camera) to document pixels; false behind the camera.
   bool ProjectPoint(const float p[3], float& x, float& y, float* depth = nullptr);
   // The 3D gizmo's frame: the world axis the X, Y and Z rotations turn about, and the card's right and down.
   void CardAxes(const Layer& l, float rot[3][3], float card[2][3]);
   // The four corners in document pixels (top left, top right, bottom right, bottom left), after the crop.
   bool Corners(const Layer& l, float out[8]);
   // The document box a layer covers; a group: the union of its children.
   bool Bounds(int id, float lo[2], float hi[2]);
   // Whether the layer shows (its own eye and every parent's).
   bool Shown(const Layer& l);
   INode* Source(const Layer& l) const;       // node layers, through bypass; nullptr = missing
   INode* MaskSource(const Layer& l) const;
   INode* BrushSource(int slot) const;        // the doc's brush tip/grain/colour node, through bypass
   INode* NodeThrough(uint64_t uid) const;    // any uid, through bypass; nullptr = gone
   // Effect stacks as text (presets, .inf2dfx): every effect of the layer; parsing replaces them.
   static std::string EffectsText(const Layer& l);
   static bool ParseEffects(const std::string& text, Layer& l);
   // A native effect's settings as a layer, for the adjustment shader.
   static Layer AdjLayerOf(const Effect& e);
   // The effect stack and the adjustment extras as text lines for layer `id`; parsing takes one line's key and the
   // rest after the id, false for a key it does not know.
   static void WriteEffectLines(std::ostream& o, const Layer& l, int id);
   // A layer's styles (fx and their extras) as a preset's text ("inf2dstyle" first), and back; Parse replaces them all.
   static std::string StyleText(const Layer& l);
   static bool ParseStyle(const std::string& text, Layer& l);
   static bool ParseEffectLine(const std::string& key, std::istream& s, Layer& l);
   unsigned long long mEffDraws = 0;   // effect stacks drawn (tests: an unchanged stack is not redrawn)
   unsigned long long mEffRuns = 0;    // single effects run (the effect cache skips the unchanged ones)
   unsigned long long mBatched = 0, mPasses = 0;   // layers drawn in a batch / single passes (tests)
   // Colour Lookup: a .cube or .3dl file's size and RGB table (size^3 rows, red fastest); false when it cannot be read.
   static bool ReadCube(const std::string& path, int& size, std::vector<float>& rgb);
   // The .cube and .3dl files in a folder (not hidden, not folders, under the size cap), by name ignoring case.
   static std::vector<std::pair<std::string, std::string>> FolderLuts(const std::string& dir);
   // Levels' Auto: per channel black and white at the 0.1 % tails of the picture the adjustment works on: id 0 the
   // document, an adjustment layer the picture under it, effect >= 0 that layer alone with effects from there on off.
   bool AutoLevels(int id, float out[3][4], int effect = -1);
   // A small luminance histogram (bins, peak 1) of the same picture: the panel draws it in Levels and Curves.
   bool Histogram(int id, std::vector<float>& bins, int count = 64, int effect = -1);
   // The picture the adjustment at (id, effect) works on, top-down RGBA8 at document size (see AutoLevels).
   bool PictureUnder(int id, int effect, int frameId, std::vector<uint8_t>& rgba);
   // Every layer under this one (it and the layers over it hidden), composited and finished.
   bool RenderBelow(int id, int frameId, std::vector<uint8_t>& rgba);
   // Only these layers (and what they hold) drawn as they look, the groups holding them passed through.
   bool RenderSet(const std::vector<int>& set, int frameId, std::vector<uint8_t>& rgba);
   // The box (document px) of what these layers show as they look: masks, crops and empty pixels left out. False
   // when nothing shows.
   bool VisibleBounds(const std::vector<int>& set, int frameId, float lo[2], float hi[2]);
   // Photoshop's Cmd-click on a layer thumbnail: what the layer shows (masks included) becomes the selection, by op.
   bool SelectLayerPixels(int id, int op, int frameId);
   bool SelectMaskPixels(int id, int op);   // the pixel mask as the selection
   // The selection `was` (bottom row first) carried along by a layer moving from `before` to `after`: the marquee
   // follows the pixels it lifted.
   void CarrySelection(const std::vector<uint8_t>& was, const Layer& before, const Layer& after);

   // Document edits that keep every layer's picture where it is.
   void CanvasSize(int w, int h, int anchor);   // anchor 0..8, row major from top left
   void ImageSize(int w, int h);                // scales every layer with the document
   // deletePixels: paint layers lose what falls outside the new canvas (Delete Cropped Pixels); type and node
   // (smart) layers stay whole either way.
   void CropTo(float x0, float y0, float x1, float y1, bool deletePixels = false);   // document pixels
   // A turned crop (Photoshop's crop at an angle, Straighten): the picture turns by -deg (degrees, the box's turn
   // clockwise on screen) about the box centre (cx, cy), then the document is cropped to the w x h box. One step.
   void CropRotated(float cx, float cy, float w, float h, float deg, bool deletePixels = false);
   // Image > Image Rotation (PhotoCraft image.imageRotation.*): the whole canvas turned clockwise by deg about its centre
   // and grown to the turned picture's bounds. Right angles carry the guides across; other angles drop them, as a
   // turned crop does. Fills, groups and adjustments cover the page and do not turn. One step; commits.
   void RotateCanvas(float degCw);
   // Image > Image Rotation > Flip Canvas Horizontal / Vertical: every layer mirrored about the document's middle, the
   // guides with it. Commits.
   void FlipCanvas(bool vertical);
   // Image > Reveal All: the canvas grown to take in every shown layer's bounds (layers stay where they are on the
   // picture). False when everything already fits.
   bool RevealAll();
   // Layer > Matting (PhotoCraft layer.matting.*) on a paint layer's own pixels: mode 0 Defringe (a pixel at the edge,
   // alpha under 255, takes the colour of the nearest solid pixel within width px), 1 Remove Black Matte and 2 Remove
   // White Matte (the colour un-mixed from a black or white background by its alpha), 3 Colour Decontaminate (the soft
   // edge takes the solid inside's colour; width is the amount, 0..100). Unlocked paint layers; false + err otherwise
   // or when no pixel changed.
   bool Matting(int layerId, int mode, int width = 1, std::string* err = nullptr);
   // Image > Adjustments > Equalize and Image > Auto Tone / Auto Contrast / Auto Color, baked into a paint layer's
   // pixels (inside the selection when there is one, by its share). mode 0 Equalize (one table from the red, green and
   // blue histogram together, so brightness spreads evenly), 1 Auto Tone (each channel stretched on its own, 0.1% clipped),
   // 2 Auto Contrast (one stretch for all three, so colours keep their balance), 3 Auto Color (each channel stretched,
   // then its midtones moved to neutral grey). False + err for a locked, empty or non-paint layer.
   bool AutoTone(int layerId, int mode, std::string* err = nullptr);
   // Edit > Find and Replace Text (PhotoCraft edit.findAndReplaceText): every match of `find` in the text layers
   // (all of them, or just `ids` when given) replaced by `with`, runs kept. Returns how many were replaced.
   int FindReplaceText(const std::string& find, const std::string& with, bool matchCase, const std::vector<int>& ids = {});
   // Layer > Layer Style > Create Layer: each fx on the layer drawn alone into a pixel layer of its own above it, and the
   // fx turned off on the layer, so the picture looks the same. Returns the new layers' ids (none when it has no fx).
   std::vector<int> FxToLayers(int id, int frameId);
   // Layer > Rasterize > Fill Content: a fill layer drawn once into a paint layer in its place (name, blend, opacity,
   // clip and visibility kept). Returns the new layer, 0 for anything but a fill layer.
   int RasterizeFillLayer(int id, int frameId);
   // Layer > Layer Style > Scale Effects: every fx size, distance and stroke width on the layer scaled by pct / 100.
   bool ScaleEffects(int id, float pct);
   // Layer > Layer Style > Global Light: the light angle of every shadow, bevel and satin in the document.
   void SetGlobalLight(float angle);
   // File > Export > Paths to Illustrator: the document's saved paths (and Work Path) as one SVG document; empty when
   // there are none.
   std::string PathsSvg();
   // File > Export > Color Lookup Tables (PhotoCraft file_cmds export_clut): an n x n x n lattice laid over the canvas
   // in place of the bottom paint layer (the Background), the visible stack above it composited, and each lattice
   // point's result written as a .cube (red fastest). Works on a copy; this document is not changed. Values are on
   // 1/255 steps (paint layers and the composite are 8-bit). Empty with `err` set when the canvas has too few pixels.
   std::string ColorLookupCube(int n, const std::string& title, std::string* err = nullptr);
   // Layer > Arrange > Reverse: the given layers that share the first one's parent swap stacking slots end for end.
   // False when fewer than two qualify.
   bool ReverseLayers(const std::vector<int>& ids);
   // Select > Reselect: the selection the last Deselect dropped, back (false when there is none or the canvas changed size).
   bool Reselect();
   // Layer > Vector Mask > Vector Mask from Current Path: the named path (the Work Path by default) becomes layer id's
   // vector mask, on. False when there is no such path or no such layer.
   bool VectorMaskFromPath(int id, const std::string& name = kWorkPath);
   // Image Size with a resolution (PhotoCraft image.imageSize): dpi > 0 sets it. keepPrintSize resamples so the print
   // size stays (a side given still wins, the other keeping the proportions); without it the pixels stay and only the
   // resolution changes unless w / h are given. Type keeps its pixel size, so it scales with the pixels only.
   // nearest: paint layers sample nearest neighbour from then on, so a reduction keeps source values (Resample: Nearest).
   // preserveDetails (Resample: Preserve Details, PhotoCraft Resample::PreserveDetails): an enlargement resamples each
   // plain paint layer's pixels with Lanczos, then sharpens them with a 30% Unsharp Mask of radius 0.6 x the scale. A
   // reduction, or a layer that is turned, sheared, warped or masked, scales as Smooth does.
   void ImageSizeDpi(int w, int h, float dpi, bool keepPrintSize, bool nearest = false, bool preserveDetails = false);
   // The Crop tool's target W x H x Resolution: crop to the box (turned by deg when not 0), then resample the result to
   // tw x th (0 = as cropped) and set dpi (0 = keep). One edit.
   void CropToTarget(float x0, float y0, float x1, float y1, float deg, int tw, int th, float dpi);
   // The Crop tool's Fill: Content-Aware (PhotoCraft crop_fill). After the crop (turned by deg when not 0), the area the
   // old canvas does not cover (corners a turn uncovers, strips an extension adds) is rebuilt from layer id's pixels
   // around it, each 8-connected piece on its own, into a new paint layer above id. Returns the new layer's id, or 0
   // when nothing was uncovered (the crop still happens).
   int CropContentAware(int id, float x0, float y0, float x1, float y1, float deg, bool deletePixels = false);
   // Clone from another document (PhotoCraft cloneSource.set with a document): the Clone Stamp reads these pixels
   // (top-down straight RGBA, w x h, in that document's own px) instead of this document's; the offset is as for a
   // source here. With Wrap the source repeats at its own edges. Empty clears it.
   void SetCloneExternal(const std::vector<uint8_t>& rgba, int w, int h);
   bool HasCloneExternal() const { return !mCloneExt.empty(); }
   // Its parts. map takes a cropped-canvas point (u, v) to the old document: x = a u + b v + e, y = c u + d v + f.
   // A pixel is covered when its centre lands inside the old ow x oh canvas by the margin (half the pixel's projected
   // size, one more px for a turn's blended edge). Labels: 0 covered, kUnlabelled uncovered, then 1-based pieces;
   // the pieces' bounds (x0, y0, x1, y1 exclusive) come back in label order.
   static constexpr uint32_t kUnlabelled = 0xffffffffu;
   static double CropMargin(const double map[6], bool rotated);
   static bool CropCovered(const double map[6], double ow, double oh, int u, int v, double margin);
   static std::vector<std::array<int, 4>> LabelComponents(std::vector<uint32_t>& labels, int w, int h);
   // Crop and Straighten Photos (PhotoCraft scancrop): the photos on a flatbed scan (top-down straight RGBA, w x h),
   // each a centre, its sides along its own axes and the turn (degrees, -45..45) of its x axis, in reading order.
   struct FoundPhoto
   {
      double cx = 0, cy = 0, w = 0, h = 0, angle = 0, area = 0;
   };
   static std::vector<FoundPhoto> FindPhotos(int w, int h, const std::vector<uint8_t>& rgba);
   // Each photo found on layer id becomes its own upright paint layer at the photo's centre, above id. The count made.
   int StraightenPhotos(int id);
   // Perspective Crop: the quad q (TL TR BR BL, document px) becomes the whole w x h document, every layer
   // carried by the same projective map (a corner warp, so it stays editable). The size a side gets when it is
   // 0: both 0 is the rectangle the quad shows in perspective (PhotoCraft's free size), one 0 keeps the quad's
   // mean-edge proportions. False, with nothing changed, when q is not convex or a layer reaches past the horizon.
   static bool PerspectiveCropSize(const float q[8], float cx, float cy, int w, int h, int& outW, int& outH);
   bool PerspectiveCrop(const float q[8], int w = 0, int h = 0);

   // The whole document as saved, for duplicating and copying it.
   const std::string& DocText() const { return mText; }
   void SetDocText(const std::string& text)
   {
      if (mText != text)
      {
         mText = text;
         mTextRev++;
      }
   }

   // ---- paint (Block B) ------------------------------------------------
   // A new empty paint layer at the document's size, above `above`.
   int AddPaintLayer(int above = 0);
   // Adds a white (all shown) pixel mask; false when the layer cannot have one.
   bool AddPixelMask(int id);
   // The selection made into the layer's pixel mask (all shown without one).
   bool MaskFromSelection(int id);
   void RemovePixelMask(int id);
   // Layer > Layer Mask > Apply: a paint layer's alpha times its pixel mask (soft values kept as they show), then the
   // mask goes. A disabled mask hides nothing: it is only removed. False: no mask, not a paint layer, or the mask and
   // the pixels are not the same size.
   bool ApplyPixelMask(int id);
   // Invert with the mask targeted: white becomes black across the whole mask.
   bool InvertPixelMask(int id);
   // Layer Mask > From Transparency: a paint layer's alpha becomes its mask (times one already there, same size),
   // over the whole layer box, and its pixels opaque. False: not an unlocked paint layer with pixels.
   bool MaskFromTransparency(int id);
   // Layer Mask > Hide Selection: a new mask hiding the selection. False: no selection, or a mask is there already.
   bool MaskHideSelection(int id);
   // Mask All Objects: Select Subject's matting, run on a worker, lands in the layer's pixel mask (replacing one)
   // through AiSelectPoll; the selection is left as it was. False: nothing to read, or a selection run is waiting.
   bool MaskAllObjects(int id);
   // Mask view (backslash): the layer's pixel mask over the picture as Photoshop's rubylith, document size: clear
   // where the mask shows, half red where it hides. A view only: no pixel changes. 0 = no mask.
   unsigned MaskViewTexture(int id);
   // The layer's pixel mask through its box at document size (bottom row first, 0..255).
   bool MaskInDoc(int id, std::vector<uint8_t>& out);
   // Filter mask: added white (the effects everywhere) on a layer with an effect stack; false otherwise.
   bool AddFilterMask(int id);
   void RemoveFilterMask(int id);
   // The filter mask's grey, document size, bottom row first (0..255).
   bool FilterMaskPixels(int id, std::vector<uint8_t>& out);
   // Clear / Fill with the filter mask targeted: grey (0..1) laid in the selection (soft edges kept), or everywhere
   // without one. One commit.
   bool FillFilterMask(int id, float grey);
   // Gaussian blur of the filter mask (sigma px), inside the selection when there is one: feathers its edges.
   bool BlurFilterMask(int id, float sigma);
   // Copy with the filter mask targeted: a new paint layer of the mask's grey (opaque), cut to the selection. The
   // layer mask is never part of it. 0 = no filter mask.
   int FilterMaskToLayer(int id, int above);
   // Painting on a layer (target 0) or its pixel mask (1) or the quick mask (2) or its filter mask (3).
   // Points are document pixels. EndPaint stores the touched tiles and commits.
   bool BeginPaint(int id, int target, const BrushEngine::Brush& b, float x, float y, float pressure);
   void PaintTo(float x, float y, float pressure);
   void SetPaintMeta(float tiltX, float tiltY, float rotDeg, double timestamp) { mStroke.SetPenMeta(tiltX, tiltY, rotDeg, timestamp); }
   void PaintTick(float dt) { mStroke.Tick(dt); }
   // The brush may be moving (a modulator on its size / opacity / flow): the stroke follows it from the next dab.
   void PaintFollow(const BrushEngine::Brush& b);
   void EndPaint();
   // Shape Snap: the stroke so far thrown away and drawn again along xy (doc px), on the same layer and target with
   // the same brush, at full pressure. The stroke stays open (EndPaint on release). False when nothing is painting.
   bool RepaintStroke(const std::vector<float>& xy);
   bool Painting() const { return mStroke.Active() || mArt.on; }
   // Art History: the History Brush paints posed dabs that sample the History source (PhotoCraft art_history).
   // Set before BeginPaint; it applies to a History Brush stroke on a layer's pixels only.
   struct ArtOptions
   {
      bool on = false;
      int style = 0;            // ArtHistory::Style
      float area = 50.0f;       // 0..500 px: how far the dabs spread
      float tolerance = 0.0f;   // 0..1: how much a spot must have changed before a dab paints it
   };
   void SetArtHistory(const ArtOptions& o) { mArtOpt = o; }
   const ArtOptions& ArtHistoryOptions() const { return mArtOpt; }
   static constexpr float kArtAreaMax = 500.0f;
   int PaintingLayer() const { return mPaintId; }
   // Bucket fill at a document point, within `tolerance` (0..255) of the
   // clicked colour; contiguous or everywhere; sampled from the layer or the picture.
   bool Bucket(int id, float x, float y, const float rgb[3], float opacity, int tolerance, bool contiguous, bool sampleAll);
   bool BucketPattern(int id, float x, float y, float opacity, int tolerance, bool contiguous, bool sampleAll, float scale);
   static constexpr float kPatternScaleMin = 0.01f;
   // ---- Remove tool (ai-tools.md 1.8) ----
   // One stroke of the Remove tool: its points in document px (top row first) and its own brush radius.
   struct RemoveStroke
   {
      std::vector<float> xy;   // x0 y0 x1 y1 ...
      float size = 20.0f;      // the brush's diameter, document px
      float Radius() const { return std::max(0.5f, size * 0.5f); }
      size_t Points() const { return xy.size() / 2; }
      float X(size_t k) const { return xy[k * 2]; }
      float Y(size_t k) const { return xy[k * 2 + 1]; }
      // Adds a point unless it repeats the last one.
      void Add(float x, float y)
      {
         if (xy.empty() || X(Points() - 1) != x || Y(Points() - 1) != y)
         {
            xy.push_back(x);
            xy.push_back(y);
         }
      }
   };
   // Removes what the strokes cover, all of them as one job: a stroke that closes on itself takes in what it
   // encloses, the hole grows 2 px past the object's halo, the selection (if any) limits it, and the pixels are
   // rebuilt from around it (a membrane fill for the colour, patches from nearby for the texture). It reads the
   // layer `id`, or the picture with sampleAll; it writes into `id`, or with newLayer into a new paint layer above
   // `id` named "Remove Tool Edits" (then " 1", " 2": the first free name). Returns the layer written, 0 when
   // nothing changed (an empty layer, a hole the selection hides, a locked or transformed layer).
   // ai: when the opt-in Inpaint pack (MI-GAN) is installed, the hole's colour comes from it where the pixels round the
   // hole are opaque; anywhere else (or without the pack) the classic fill stays. RemoveUsedAi() reports the last call.
   int Remove(int id, const std::vector<RemoveStroke>& strokes, bool sampleAll, bool newLayer, bool ai = false);
   bool RemoveUsedAi() const { return mRemoveUsedAi; }
   // The name the next new Remove layer takes.
   std::string RemoveLayerName() const;
   // Gradient from a to b (document px), colour A to B; radial when `radial`.
   // kind: 1 linear, 2 radial, 3 angle, 4 reflected, 5 diamond.
   // extend: past the ends 0 holds the end colour, 1 repeats, 2 reflects; dither breaks up 8-bit banding.
   // method: 0 the straight ramp; 1 Smooth, Photoshop's measured Classic Smooth curves (colour every tenth, opacity every
   // quarter) at 100 % smoothness; 2 Classic, 3 Perceptual, 4 Linear and Smooth below 100 % keep the straight ramp
   // (not measured; PhotoCraft gradient_alpha_method_tests).
   bool Gradient(int id, float ax, float ay, float bx, float by, const float a[4], const float b[4], int kind, float opacity = 1.0f,
                 int extend = 0, bool dither = false, int method = 0, float smoothness = 1.0f);
   // The picture's colour (display values) at a document point.
   // size: 1, 3 or 5 px square, averaged. layer: read that paint layer alone (0 = the whole picture).
   // size is the N of an N by N average (1 = point). zoom > 0 and <= 1 sizes the box as Photoshop does:
   // (N+1) screen pixels, so at 50 % a 3 by 3 covers 8 x 8 document pixels; above 100 % (or zoom 0) it is
   // the centred N x N square.
   bool Pick(float x, float y, float rgb[3], int size = 1, int layer = 0, float zoom = 0.0f);
   // The eyedropper's box in document pixels for pixel (px, py), clipped to w x h; false when empty.
   static bool PickBox(int px, int py, int size, float zoom, int w, int h, int& x0, int& y0, int& x1, int& y1);
   // ---- retouch (Affinity's photo tools) ---------------------------------
   // The Undo brush paints back the layer as it was when first shown (or when SetUndoSource last ran).
   void SetUndoSource(int id);
   // History snapshots (Photoshop's History panel snapshots): the whole document at a moment, kept for this session
   // only (not saved, as in Photoshop). A snapshot can be gone back to, or made the History source: the Undo brush,
   // Fill from History and Erase to History then paint back to each paint layer as it was in that snapshot.
   struct Snapshot { std::string name, text; int id = 0; };   // id: stable while others are renamed or deleted
   const std::vector<Snapshot>& Snapshots() const { return mSnapshots; }
   // The index of the new snapshot. replace: a snapshot of that name already there goes (Photoshop's New Snapshot >
   // Replace Existing), the new one is added at the end.
   int AddSnapshot(const std::string& name, bool replace = false);
   // History Options > Automatically Create New Snapshot When Saving: a snapshot named `name` (the time), none when
   // the document has not changed since the last one this made (or that one was deleted). The index, -1 for none.
   int SnapshotOnSave(const std::string& name);
   // History Options > Automatically Create First Snapshot: once per document, when it is first shown.
   bool FirstSnapshotDone() const { return mFirstSnapDone; }
   void MarkFirstSnapshotDone() { mFirstSnapDone = true; }
   // Photoshop's New Snapshot From: the full document, the visible layers merged into one, or one layer alone (with
   // its groups). The document itself is left as it was. The index of the new snapshot, -1 when it cannot.
   enum class SnapFrom { Document, Merged, Layer };
   int AddSnapshotFrom(const std::string& name, SnapFrom from, int layerId, int frameId);
   bool RenameSnapshot(int i, const std::string& name);
   bool DeleteSnapshot(int i);
   bool RestoreSnapshot(int i);                     // the document becomes the snapshot (the caller pushes undo)
   bool SetHistorySource(int i);                    // -1: each layer as it is now
   // A History panel state as the source: the document text it holds, and its place in the history (counted from
   // the first state ever, so it stays put as older states fall off). HistorySource() is then kSourceState.
   static constexpr int kSourceState = -3;
   // The state the source was is gone (a new step discarded it from Redo): the History brush and Fill > History
   // refuse until a source is set. HistorySource() is kSourceNone.
   static constexpr int kSourceNone = -2;
   bool SetHistorySourceText(const std::string& text, long long depth);
   long long HistorySourceDepth() const { return mHistorySrc == kSourceState ? mHistorySrcDepth : -1; }
   void DropHistorySource();
   int HistorySource() const { return mHistorySrc; }
   // What lives only for this session (snapshots, the History source, the first-snapshot mark), carried across Undo
   // and Redo, which rebuild the node from its text.
   // What the History source gives a layer it does not hold (Photoshop): when the state had one layer, that
   // layer's own pixels (not its opacity), or a lone shape's solid colour (white for any other shape or layer);
   // with more layers the History Brush and Erase to History refuse ("did not exist").
   struct SourceLack
   {
      enum Kind { kRefuse = 0, kTiles, kColour };
      int kind = kRefuse;
      std::vector<std::string> tiles;
      int pw = 0, ph = 0;
      float rgba[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
   };
   // Why the last History Brush / Erase to History stroke was refused (empty: it was not).
   const std::string& HistoryRefusal() const { return mHistoryRefusal; }
   struct Session
   {
      std::vector<Snapshot> snapshots;
      int nextSnapId = 1, historySrc = -1, saveSnapId = 0;
      long long srcDepth = -1;
      bool firstSnapDone = false;
      std::map<int, std::vector<std::string>> undoTiles;
      bool sourceAll = true;
      std::set<int> sourceIds;
      SourceLack sourceLack;
   };
   Session TakeSession() const;
   void PutSession(const Session& s);
   bool FillFromHistory(int id, float opacity);
   // The Pattern Stamp's tile (RGBA, rows top first). key names the tile so the same one is not uploaded again.
   bool SetPattern(const std::vector<uint8_t>& rgba, int w, int h, uint64_t key);
   // Built-in pattern tiles (Photoshop ships a few to start with): names, and the pixels of one by index.
   static const std::vector<std::string>& PatternNames();
   static bool BuiltinPattern(int which, std::vector<uint8_t>& rgba, int& w, int& h);     // the layer inside the selection becomes the History source
   // Rebuilds the masked pixels (mask 0..255, w x h) from around them; `off` px to a clean patch, or the best nearby
   // one when autoOff. Rows and offset in the same frame as px.
   static bool RemoveRegion(std::vector<uint8_t>& px, int w, int h, const std::vector<uint8_t>& mask);
   static bool HealRegion(std::vector<uint8_t>& px, int w, int h, const std::vector<uint8_t>& mask, int ox, int oy, bool autoOff);
   // Patch: the selected pixels healed from the place (dx, dy) document px away.
   // Patch: the selection mended from where it was dragged to; selIsSource sends its own pixels there instead;
   // transparent keeps half of what was there.
   bool PatchSelection(int id, float dx, float dy, bool selIsSource = false, bool transparent = false);
   // Content-aware move / extend: the selection's content placed (dx, dy) document px away (scaled and turned
   // about its centre when asked), its edge blended into what is there; move also fills the old place.
   // patch: the selection is mended from the content (dx, dy) away instead (the Patch tool's Content-Aware mode).
   struct CamParams
   {
      float dx = 0, dy = 0;
      bool extend = false;
      int structure = 4;   // 1..7: how much of the content's edge is rebuilt (1 = the most)
      int color = 0;       // 0..10: how far the content's colour follows its new place (above 5)
      float scaleX = 100, scaleY = 100, rotate = 0;   // percent, degrees clockwise
      bool sampleAll = false;
      int target = 0;      // 0 pixels, 1 layer mask, 3 filter mask
      bool patch = false;
   };
   // The solve itself, on a top-down RGBA picture and selection (both W x H): out is the result, write the
   // pixels it changed (255), selOut where the selection goes. Returns "" or why it was refused.
   static std::string ContentAwareSolve(const std::vector<uint8_t>& src, int W, int H, const std::vector<uint8_t>& sel,
                                        const CamParams& p, std::vector<uint8_t>& out, std::vector<uint8_t>& write,
                                        std::vector<uint8_t>& selOut);
   bool ContentAwareMove(int id, const CamParams& p, std::string* err = nullptr);
   // The same solve, the document untouched, on a copy scaled so the selection and its landing are at most maxArea
   // px (0 = full size): rgba (top-down, pw x ph) covers the document rect r (x0, y0, x1, y1), clear outside the
   // changed pixels.
   bool ContentAwarePreview(int id, const CamParams& p, int maxArea, std::vector<uint8_t>& rgba, int& pw, int& ph, float r[4],
                            std::string* err = nullptr);
   // Blemish removal: a disc (document px) healed from the best clean place nearby.
   bool Blemish(int id, float x, float y, float radius);
   // Flood erase: the region the wand would pick at (x, y) cleared; the selection stays as it was.
   bool FloodErase(int id, float x, float y, int tolerance, bool contiguous, bool sampleAll);
   // Object selection: the thing inside a box (document px) told from what is round its edge, as a selection.
   void SelectObject(float x0, float y0, float x1, float y1, int op, bool sampleAll, int layerId);
   // The same with the "select" pack's model (SAM 2.1): a click (x0 == x1, y0 == y1) takes the whole object under it,
   // a box the thing inside it. The picture is analysed once on a worker (about 1.5 s); until then the prompt waits and
   // AiSelectPoll applies it. Returns 0 when the pack is missing (call SelectObject), 1 applied, 2 waiting.
   int SelectObjectAi(float x0, float y0, float x1, float y1, int op, bool sampleAll, int layerId);
   // A click without the pack: the shape under it. On a picture with transparency, the connected non-clear pixels
   // (their alpha kept as soft coverage); where that would be nearly everything, the pixels reached through small
   // steps between neighbours (a smooth ramp is one object). False when the click is on clear pixels or nothing can be read; the
   // selection then follows op with an empty region (New clears it, Add keeps it).
   bool SelectObjectPoint(float x, float y, int op, bool sampleAll, int layerId);
   // Select Subject: the main subject of the picture. The system's matting (Vision on macOS, u2netp elsewhere) finds it
   // on a worker; with the "select" pack SAM then redraws it from its box (sharper edges, COCO median IoU 0.77 -> 0.85),
   // keeping the matting's own mask when the two disagree. False when the picture can't be read.
   bool SelectSubject(int op, bool sampleAll, int layerId);
   // Block 5A ML selection & OCR helpers (fallback cleanly when packs are absent).
   bool SelectText(int op, bool sampleAll, int layerId, std::string* outHint = nullptr);
   int ExtractTextLayers(bool sampleAll, int layerId, std::string* outHint = nullptr);
   bool SelectAllObjectsAi(int op, bool sampleAll, int layerId, std::string* outHint = nullptr);
   bool PreviewSubjectMatte(int op, bool sampleAll, int layerId);
   int UpscaleLayer2x(int layerId, std::string* outHint = nullptr);
   int LineArtLayer(int layerId, std::string* outHint = nullptr);
   int ColorizeLayer(int layerId, std::string* outHint = nullptr);
   // Once a frame: applies a waiting prompt when its picture is ready. True when the selection changed.
   bool AiSelectPoll();
   bool AiSelectWaiting() const { return mAiWait.on || mSubjectJob.valid(); }
   // A region (document px, bottom row first, 0..255) joined to the selection by op (kSelNew, Add, Sub, Intersect).
   void CombineSelection(const std::vector<uint8_t>& region, int op);
   // Live selection dialogs (Select and Mask, Color Range; ai-tools.md 1.5-1.6). LiveSelBegin keeps the selection as it
   // was and reads the picture once (the layer, or everything with sampleAll); each preview redraws the selection from
   // that copy without an undo step; LiveSelEnd keeps the result (one stored selection) or puts the copy back.
   bool LiveSelBegin(bool sampleAll, int layerId);
   bool LiveSelActive() const { return !mLivePic.empty(); }
   // The live dialog's picture at a document point (top row first), 0..1: Color Range's eyedropper.
   bool LivePixel(float x, float y, float rgb[3]) const;
   void LiveSelEnd(bool keep);
   // Select and Mask: the kept selection's edge refined against the picture (needs a selection).
   void RefinePreview(const SelectMaths::RefineParams& p);
   // Select and Mask on a targeted layer mask with no selection: the mask (through its box) is what it refines.
   bool LiveSelFromMask(int id);
   // Refine Edge Brush: a dab (document px, top row first) where the edge is redrawn from the picture; erase (Alt)
   // takes it back. The next RefinePreview shows it.
   void LiveRefineDab(float x, float y, float r, bool erase);
   // True once after an object click or Select Subject changed the selection under Select and Mask.
   bool LiveBaseChanged();
   // Select and Mask's outputs, after LiveSelEnd(true): 1 the layer's pixel mask, 2 a copy of the layer masked by
   // the selection with its edge colours decontaminated by `decon` (0..1). Returns the layer that took it (0 = none).
   int RefineOutput(int output, int layerId, float decon);
   // Color Range: each pixel's share of the range (samples in document px, top row first) joined by op. With a
   // selection and op New the range is looked for only inside it, as in Photoshop. invert flips the range first.
   void ColorRangePreview(const std::vector<SelectMaths::Sample>& s, const SelectMaths::RangeParams& p, bool invert, int op);
   // Depth Select (ai-tools.md 1.7): the live picture's depth map from Depth Anything, asked for once per dialog.
   // LiveDepthPoll: 1 the map is here, 0 still analysing, -1 no depth model (or it failed).
   int LiveDepthPoll();
   bool LiveDepthReady() const { return !mLiveDepth.empty(); }
   // The map's value (0 far .. 1 near) at a document point, top row first; < 0 when there is none.
   float LiveDepthAt(float x, float y) const;
   // Full between lo and hi (0 far .. 1 near), falling off over soft, joined by op as Color Range is.
   void DepthPreview(float lo, float hi, float soft, bool invert, int op);
   // Focus Area (ledger-gaps Block A): the in-focus part of the live picture (SelectMaths::FocusMap / FocusSelect,
   // the map made once per noise level), joined by op as Color Range is. range and noise 0..1.
   void FocusPreview(float range, float noise, bool invert, int op);
   // Select > Grow (contiguous) / Similar (everywhere): the selection plus every pixel within the Magic Wand's
   // tolerance of a selected colour (SelectMaths::GrowMatch). Reads the layer, or everything with sampleAll.
   // false = no selection or nothing to read.
   bool GrowSelection(bool similar, int tolerance, bool sampleAll, int layerId);
   // Tests: a made-up map (document px, top row first) in place of the model's.
   void SetLiveDepth(const std::vector<float>& topDown);
   // Quick Select with edges (the selection brush's Edges mode; ai-tools.md 1.6): each dab is the brush disc grown to
   // the edges round it. The picture it reads: the active paint layer, or everything with sampleAll, an adjustment
   // or a non-pixel layer; an active group without sampleAll has nothing to read, so a dab is the disc alone.
   bool QuickSelectBegin(bool sampleAll, int layerId);
   void QuickSelectDab(float x, float y, float radius, bool subtract);   // document px, top row first
   // enhanceRadius > 0: Enhance Edge, the stroke's edge refined (Select and Mask's radius and smooth) where it changed.
   void QuickSelectEnd(float enhanceRadius = 0.0f, float enhanceSmooth = 0.0f);
   // Lens Blur: true once a depth map asked for by a Lens Blur layer has landed (the canvas redraws then).
   bool LensDepthPoll();
   // Forget a Lens Blur layer's depth so the picture below is analysed again (after it changed).
   void LensDepthReset(int layerId);
   // Lens Blur's state for its rows: 1 depth ready, 0 analysing, -1 no depth model (the blur is even everywhere).
   int LensDepthState(int layerId) const;
   // Tests: a made-up depth (document px, top row first, 0 far .. 1 near) for a Lens Blur layer.
   void SetLensDepth(int layerId, const std::vector<float>& topDown);
   // One call for the agent and tests: Begin, preview, End(true).
   bool SelectColorRange(const std::vector<SelectMaths::Sample>& s, const SelectMaths::RangeParams& p, bool invert, int op,
                         bool sampleAll, int layerId);
   // Image > Adjustments > Replace Color (PhotoCraft adjust_cmds): the paint layer's colours in the range Color Range
   // finds for the same clicks (samples document px, top row first) shift by hue (degrees), saturation and lightness
   // (-100..100), each pixel in proportion to its share; a selection limits where. Paint layers that fill the
   // document only; false + err otherwise or for a sample outside the document.
   // fromRgb: the From colour (display 0..1); clicks with no add among them start from it (PhotoCraft: subtracting
   // from a single colour). A colour that is not three finite 0..1 values is refused before anything changes.
   bool ReplaceColor(int layerId, const std::vector<SelectMaths::Sample>& s, const SelectMaths::RangeParams& p, float hue,
                     float sat, float light, std::string* err = nullptr, const float* fromRgb = nullptr);
   // Image > Adjustments run destructively (PhotoCraft image.adjustments.*): `adj`'s settings (an adjustment layer's
   // type and values) baked into a paint layer's own pixels; a selection limits where, by its share. Paint layers that
   // fill the document, unmoved and unlocked; Lens Blur (it waits for a depth model) is refused. False + err otherwise.
   bool ApplyAdjustment(int layerId, const Layer& adj, std::string* err = nullptr);
   // Image > Adjustments > Match Color (PhotoCraft algo/tone.rs match_color): the paint layer's CIELab mean and spread
   // moved to the source picture's (straight RGBA8, display values; null = the layer itself). luminance / intensity
   // scale L and a, b (100 = as is), fade (0..100) mixes back toward the original, neutralize sends the mean colour to
   // grey. Inside the selection when there is one; transparent pixels are skipped.
   bool MatchColor(int layerId, const uint8_t* srcRgba, size_t srcPixels, float luminance = 100.0f, float intensity = 100.0f,
                   float fade = 0.0f, bool neutralize = false, std::string* err = nullptr);
   // Mesh warp grid: lines at rest fractions us (columns) and vs (rows) of the grid's box, both 0 .. 1 with the
   // ends included; pts the points' document positions, row by row from the top left (us.size() per row).
   // The Default grid is 4 x 4 at the thirds (Photoshop's one patch with its thirds); `deflt` stays true until a
   // split changes the lines. Points move by bilinear pieces, so a new line through the grid changes nothing.
   struct WarpGrid
   {
      std::vector<float> us { 0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f }, vs { 0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f };
      std::vector<float> pts;
      bool deflt = true;
      int Nx() const { return (int)us.size(); }
      int Ny() const { return (int)vs.size(); }
      int Count() const { return Nx() * Ny(); }
   };
   static constexpr int kWarpLinesMax = 12;   // grid lines per axis (the shader's arrays)
   enum WarpSplit { kWarpSplitCross, kWarpSplitH, kWarpSplitV, kWarpSplitRemove };
   // The grid's points laid at rest between the box corners (TL TR BR BL, document px) on its lines.
   static void WarpGridRest(WarpGrid& g, const float corners[8]);
   // Where document point (x, y) sits on the moved grid, as line fractions (s along us, t along vs).
   static bool WarpGridParam(const WarpGrid& g, float x, float y, float& s, float& t);
   // Photoshop's Split Warp Crosswise / Horizontally / Vertically at (s, t), or Remove Warp Split nearest to it,
   // applied to the moved grid and its rest grid alike. A split of the Default grid keeps the thirds across its
   // line and drops the ones it replaces, when that loses no moved point; removing the only split of such a grid
   // gives the Default grid back.
   static bool SplitWarpGrid(WarpGrid& moved, WarpGrid& rest, float s, float t, int how);
   // Mesh warp: a paint layer's pixels pulled through the grid. `from` is the layer's tiles when the warp began;
   // `moved` the grid as pulled; `rest` where its points sat when the warp began (null = the whole surface).
   // `maskFrom`: the pixel mask's tiles when the warp began; a mask on the same box then warps with the pixels. A
   // selection limits the warp of both (outside it they stay as they began).
   bool MeshWarp(int id, const std::vector<std::string>& from, const WarpGrid& moved, bool store, bool nearest = false,
                 const WarpGrid* rest = nullptr, const std::vector<std::string>* maskFrom = nullptr);
   // The Default grid's rest positions (document px) for a paint layer.
   bool MeshRest(int id, WarpGrid& out);
   // Style picker: blend, opacity, fill and layer effects copied from one layer to another.
   // Style picker parts: which of the style travels.
   enum StylePart { kStStroke = 1, kStFill = 2, kStOpacity = 4, kStEffects = 8, kStCharacter = 16, kStParagraph = 32, kStObject = 64,
                    kStAll = 127 };
   bool CopyLayerStyle(int from, int to, int parts = kStOpacity | kStEffects);
   // Transfer effects (PhotoCraft layer.layerStyle.transferEffects): drag the fx onto another layer. effect -1 takes the
   // whole style (it replaces the target's), 0..kFxCount-1 one fx kind, kFxCount + j the j-th extra (fxMore); copy keeps
   // the source's, else the source loses it. A kind the target already has goes in as an extra. False and no change for
   // the same layer, a missing or locked layer, or an effect the source does not have on.
   bool TransferEffects(int from, int to, int effect, bool copy);
   bool CanTransferEffects(int from, int to, int effect, bool copy);
   bool wandAntialias = true;   // the wand's and bucket's soft edge (panel only, not saved)

   // ---- 3D surface paint ---------------------------------------------------
   // A node layer whose source is a 3D object can be painted on its surface: a stroke is picked by ray through the
   // layer's view onto the mesh, lands by UV in the layer's skin, and stays on the object when it turns.
   struct SurfacePoint
   {
      float uv[2] = { 0, 0 };
      float pos[3] = { 0, 0, 0 };   // object space
      float facing = 0;             // 1 face-on .. 0 edge-on
      float texelsPerPx = 0;        // skin texels under one document pixel here
   };
   bool CanSurfacePaint(int id);
   bool IsObjectLayer(const Layer& l);   // a layer that shows a real 3D object
   bool HasGeometryView(int id) const { auto it = mGeo.find(id); return it != mGeo.end() && it->second != nullptr; }
   // The width of a 3D object layer's last render (it follows the document), 0 before one.
   int GeometryRenderWidth(int id) const;
   // The surface under a document point, false when the ray misses the object.
   bool SurfaceAt(int id, float x, float y, SurfacePoint& out);
   // Starts a stroke (brush.size = document px on screen). Makes the skin (side x side) on first use.
   bool BeginSurfacePaint(int id, const BrushEngine::Brush& b, float x, float y, float pressure, int side = 1024);
   void SurfacePaintTo(float x, float y, float pressure);
   // The painted colour (straight RGBA, 0..1) at a document point; false off the object or unpainted.
   bool SurfaceColor(int id, float x, float y, float rgba[4]);
   // The skin's colour at a UV (straight RGBA, 0..1).
   bool SkinAt(int id, float u, float v, float rgba[4]);
   void ClearSkin(int id);
   int SkinSide(int id);
   // The paint surface's texture and size, 0 when not a paint layer (Convert to Draw node).
   bool ReadPaint(int id, std::vector<uint8_t>& rgba, int& w, int& h);
   // Edit > Content-Aware Scale: a paint layer's pixels to nw x nh through their quietest seams (SeamCarve), so busy
   // parts keep their shape; false on a locked or non-paint layer. SeamCarve works on any w x h RGBA buffer.
   bool ContentAwareScale(int id, int nw, int nh);
   static bool SeamCarve(const std::vector<uint8_t>& rgba, int w, int h, int nw, int nh, std::vector<uint8_t>& out);
   // The composited picture as last cooked (bottom row first); false before the first cook.
   bool ReadOutput(std::vector<uint8_t>& rgba, int& w, int& h);
   // ---- layered files (Block 8) ---------------------------------------------
   // Photoshop .psd (8/16/32-bit RGB or grey in; 8-bit RGB out) and OpenRaster .ora. Loading replaces the
   // document: its size, then every layer as a paint layer with name, opacity, blend, visibility, clipping,
   // groups and (PSD) pixel masks. Saving cooks first; non-paint layers go out drawn alone. Adjustment layers stay out.
   bool LoadPsd(const std::vector<uint8_t>& bytes, std::string* err = nullptr);
   // note (optional): what Photoshop will not get live (adjustments left out, gradients and styles as pixels).
   bool SavePsd(std::vector<uint8_t>& out, int frameId, std::string* note = nullptr);
   bool LoadOra(const std::vector<uint8_t>& bytes, std::string* err = nullptr);
   bool SaveOra(std::vector<uint8_t>& out, int frameId);
   // One layer drawn alone on transparent at full opacity and Normal, rows top-down (after a cook).
   bool RenderLayerAlone(int id, int frameId, std::vector<uint8_t>& rgba);
   // The paint surface's live texture (thumbnails), 0 when none.
   unsigned PaintTexture(int id);
   // The layer's pixel mask as a texture (grey, white shows), 0 when none.
   unsigned PixelMaskTexture(int id);

   // Symmetry copies of a document point (the point itself first).
   std::vector<std::pair<float, float>> SymmetryPoints(float x, float y);
   // The document's mirrors as doc-pixel affines (x' = m0 x + m1 y + m2, y' = m3 x + m4 y + m5), identity excluded.
   std::vector<std::array<float, 6>> DocMirrors() const;
   static std::string UpperText(const std::string& in);
   // Text layer -> a vector layer of its glyph outlines, same place and colour; returns the new layer's id (0 = failed).
   int ConvertTextToShapes(int id);
   // ---- Styled runs and named type styles (Scene2DTextRuns.cpp). Byte offsets are UTF-8, snapped to characters.
   static RunStyle SummaryOf(const Layer& l);            // the layer's summary fields as a run style
   static void SetSummary(Layer& l, const RunStyle& s);
   static ParaStyle ParaOf(const Layer& l);
   static void SetPara(Layer& l, const ParaStyle& p);
   static void NormalizeRuns(Layer& l);                  // the runs cover the text; equal neighbours merge
   static void SyncTextRuns(Layer& l);                   // folds text / summary-field edits since the last sync in
   // Replaces bytes [a, b) of a synced layer's text. The new text takes the style of the first replaced character,
   // or at a caret the character before it (the first run at the start).
   static void ReplaceRunText(Layer& l, size_t a, size_t b, const std::string& ins);
   // The text becomes `now` (a text field's whole buffer). The edit is found by diff, its start kept at or before
   // `hintLo` (the field's caret or selection start before the edit), so typing takes the style before the caret.
   static void EditRunText(Layer& l, const std::string& now, size_t hintLo = std::string::npos);
   // Styles bytes [a, b); a > b changes nothing; on empty text it styles the one (empty) run.
   static void StyleRange(Layer& l, size_t a, size_t b, const std::function<void(RunStyle&)>& f);
   static std::vector<TextRun> CharRuns(const Layer& l);   // the runs as they would be synced now
   static size_t RunAt(const std::vector<TextRun>& runs, size_t at);   // the run holding byte `at` (the last at the end)
   // Through the node (saved text, undo):
   bool ReplaceText(int id, size_t a, size_t b, const std::string& ins);
   bool StyleTextRange(int id, size_t a, size_t b, const StyleAttrs& set, std::string* err = nullptr);
   // ---- Type commands (Photoshop's Type menu; ranges are UTF-8 byte offsets, a == b == npos = the whole text) ----
   // OpenType toggles: tag is liga (standard ligatures, on by default), dlig, frac, swsh, salt, ordn, titl, sups, sinf,
   // calt or ss01 .. ss20. on -1 toggles: the direction comes from the first character of the range. Every layer must
   // be an unlocked Text layer. outOn: the state set.
   static bool FeatureOn(const RunStyle& s, const std::string& tag);
   static void SetFeature(RunStyle& s, const std::string& tag, bool on);
   bool SetTypeFeature(const std::vector<int>& layers, const std::string& tag, int on, size_t a, size_t b, bool* outOn = nullptr,
                       std::string* err = nullptr);
   // Numerals (Type > OpenType > Numerals): replaces the figure tags (lnum onum pnum tnum) and keeps the others.
   enum class Numerals { Default, Lining, Oldstyle, Proportional, Tabular, ProportionalLining, TabularLining,
                         ProportionalOldstyle, TabularOldstyle, Count };
   static const char* NumeralsLabel(Numerals n);
   static Numerals NumeralsOf(const RunStyle& s);
   bool SetNumerals(const std::vector<int>& layers, Numerals n, size_t a, size_t b, std::string* err = nullptr);
   // Kerning of a range: mode 0 metrics, 1 optical, 2 off with `value` (1/1000 em).
   bool SetRangeKerning(int layer, size_t a, size_t b, int mode, float value, std::string* err = nullptr);
   // Alt+arrow between two letters: the pair before byte `at` becomes a fixed kern of what shows now plus `by`.
   bool KernPair(int layer, size_t at, float by, std::string* err = nullptr);
   // Cmd+Shift+. / Cmd+Shift+,: every run in the range steps by `by` px of shown size (the layer's scale counts),
   // never below 1 px or above 2000 px.
   bool StepTypeSize(int layer, size_t a, size_t b, float by, std::string* err = nullptr);
   // Relative steps: tracking of each run in the range, and the layer's leading (px) and baseline shift, clamped.
   bool StepTypeStyle(int layer, size_t a, size_t b, float trackingBy, float leadingBy, float shiftBy, std::string* err = nullptr);
   // Insert text (a glyph) over [a, b) of a Text layer; CRLF becomes LF. outCaret: the byte after it.
   bool InsertTypeText(int layer, size_t a, size_t b, const std::string& t, size_t* outCaret = nullptr, std::string* err = nullptr);
   static const char* LoremIpsum();
   // Paste Lorem Ipsum: into Text layer `layer` at byte `at` (npos = the end); layer 0 = a new box layer. Returns the
   // layer, -1 when `layer` is not an unlocked Text layer.
   int PasteLoremIpsum(int layer, size_t at, size_t* outCaret = nullptr, std::string* err = nullptr);
   // Fonts not installed, sorted, over every Text layer and run; replace them by `map`, or all by `fallback`.
   std::vector<std::string> MissingFonts();
   int ReplaceMissingFonts(const std::map<std::string, std::string>& map, const std::string& fallback = "");
   // Warnings a font name gives ("font 'X' is not installed; text may render using a fallback face"), empty when it is.
   static std::string FontWarning(const std::string& family);
   // A type layer's font warnings, one per missing family (create, set style and edit each refresh the last ones).
   std::vector<std::string> TypeWarnings(int layer);
   const std::vector<std::string>& LastTypeWarnings() const { return mTypeWarnings; }
   void NoteTypeWarnings(int layer);
   // Default type style: saved from a layer's first run, given to new type layers and by Load.
   bool SaveDefaultTypeStyle(int layer);
   bool LoadDefaultTypeStyle(int layer);
   bool HasDefaultTypeStyle() const { return mDefaultTypeSet; }
   const RunStyle& DefaultTypeStyle() const { return mDefaultType; }
   int UpdateAllTextLayers();
   // Check Spelling: the misspelled words of the listed Text layers (none = every one), in layer then text order.
   struct Misspelling { int layer = 0; size_t start = 0, end = 0; std::string word; std::vector<std::string> suggestions; };
   std::vector<Misspelling> CheckSpelling(const std::vector<int>& layers, const std::set<std::string>& ignore, int suggestions = 4);
   // Change one occurrence (the word must still be at [start, end)) or every whole-word occurrence; returns the count.
   bool SpellChange(int layer, size_t start, size_t end, const std::string& word, const std::string& replace, std::string* err = nullptr);
   int SpellChangeAll(const std::vector<int>& layers, const std::string& word, const std::string& replace);
   // A user dictionary (lower case, kept with the app's settings): words in it are spelled right.
   static std::vector<std::string>& UserDictionary();
   static void AddToDictionary(const std::string& w);
   static void RemoveFromDictionary(const std::string& w);
   bool HasTextLayer();
   int TextLayerByName(const std::string& name);   // 0 = none
   // Character offsets of UTF-8 byte offsets (one count per offset, in order).
   static std::vector<size_t> CharOffsets(const std::string& text, const std::vector<size_t>& bytes);
   const TextStyles& TypeStyles()
   {
      Layers();
      return mDoc.textStyles;
   }
   // Style commands. False (err says why, nothing changes, no history) on failure. A new style takes the attributes of
   // the text at byte `at` of layer `fromLayer` (0 = none: the defaults, plus `attrs` when given).
   bool NewCharStyle(int fromLayer, size_t at, uint32_t& outId, std::string* err = nullptr, const StyleAttrs* attrs = nullptr);
   bool NewParaStyle(int fromLayer, size_t at, uint32_t& outId, std::string* err = nullptr, const StyleAttrs* paraAttrs = nullptr,
                     const StyleAttrs* charAttrs = nullptr);
   bool DuplicateStyle(bool para, uint32_t id, uint32_t& outId, std::string* err = nullptr);
   bool DeleteStyle(bool para, uint32_t id);              // its text keeps its look and goes to None / Basic Paragraph
   bool RenameStyle(bool para, uint32_t id, const std::string& name);
   // Applies a character style to bytes [a, b) of a layer (a == b: the whole layer); clear drops local overrides.
   bool ApplyCharStyle(int layer, size_t a, size_t b, uint32_t id, bool clearOverrides);
   bool ApplyParaStyle(int layer, uint32_t id, bool clearOverrides);
   bool RedefineStyle(bool para, uint32_t id, int fromLayer, size_t at);   // the style takes the text's attributes there
   // Style Options: replace a style's attribute sets (nullptr keeps one); every run that uses it follows, keeping its
   // overrides. Preview returns the document text the change would make, changing nothing.
   bool SetStyleAttrs(bool para, uint32_t id, const StyleAttrs* paraAttrs, const StyleAttrs* charAttrs, std::string* err = nullptr);
   bool PreviewStyleAttrs(bool para, uint32_t id, const StyleAttrs* paraAttrs, const StyleAttrs* charAttrs, std::string& outText,
                          std::string* err = nullptr);
   // The style names at a spot ("Big", "Big+" with local overrides, "None").
   std::string StyleLabel(int layer, size_t at, bool para);

   // ---- vector and text (Block C) ---------------------------------------
   int AddVectorLayer(int above = 0);
   // A text or vector layer becomes a paint layer holding the same picture in the same place.
   bool RasterizeLayer(int id);
   // An image / node layer as a paint layer in its place (the layer drawn alone at document size); the new id, 0 when it cannot.
   int RasterizeNodeLayer(int id, int frameId);
   // Sibling layers drawn together become one Normal paint layer in the lowest one's place (Merge Down / Visible,
   // Flatten); hidden ones in the set are dropped. The new id, 0 when it cannot (layers at different levels).
   int MergeLayers(const std::vector<int>& ids, int frameId);
   // A lifted piece put back down (Photoshop's floating selection): `from` drawn plain (no masks, styles or effects,
   // Normal, full strength) into paint layer `into`'s own pixels, then removed. `into` keeps its place, mask, blend
   // and effects. False (nothing changed) when `into` is not an unlocked paint layer.
   bool StampLayerInto(int from, int into, int frameId);
   int AddTextLayer(const std::string& text, float x, float y, float boxW, int above = 0);
   // Document px <-> the layer's box px.
   void DocToBox(const Layer& l, float x, float y, float& bx, float& by);
   void BoxToDoc(const Layer& l, float bx, float by, float& x, float& y);
   // An item's outline as polylines in box px (anchors for paths), for the editor.
   static void Outline(const Shape& s, std::vector<std::vector<float>>& out);
   static bool ShapeBounds(const Shape& s, float lo[2], float hi[2]);
   // A soft shape's frame: the hard fill's painted pixels in the layer's own px (a subtracted margin left out), found by
   // TrimToPainted. False when nothing is painted.
   bool SoftShapeFrame(int id, int out[4]);
   // The painted box inside `rect` (x0 y0 x1 y1, ends exclusive), asking `painted` for the painted box of a strip
   // (empty: x1 <= x0). Strips double from each edge, so an edge takes about log2 of the side renders, not one per row.
   static bool TrimToPainted(const int rect[4], const std::function<void(const int strip[4], int painted[4])>& painted, int out[4]);
   // True when (x, y) is on the item itself: inside its fill, or within `pad` of its outline or stroke.
   static bool ShapeHit(const Shape& s, float x, float y, float pad);
   // The layer's vector or text picture (and vector mask) as a texture; 0 = none.
   unsigned VectorTexture(int id);
   unsigned VectorMaskTexture(int id);
   // Convert a live shape to an editable cubic Bezier path, split a segment, subdivide, or deform points.
   static bool ShapeToPath(Shape& s);
   // An item under the affine m (x' = m0 x + m1 y + m2, y' = m3 x + m4 y + m5). A move or a positive uniform scale keeps
   // a live shape live (box mapped, radius and corner radii scaled); a positive axis scale keeps a plain rectangle or
   // ellipse live; anything else (flip, rotate, shear, or a live box under kLiveMinPx a side, where the live parameters
   // cannot be kept) becomes the transformed path. A line maps its two ends. False when the item draws nothing.
   static constexpr float kLiveMinPx = 2.0f;
   static bool TransformShape(Shape& s, const float m[6]);
   // How a transform stretches a line along itself (axial) and across it (perpendicular); false when the two do not
   // stay at right angles (a shear, or a squash on a diagonal line) or the line has no length. PhotoCraft
   // arrow_axis_scales (Apache 2.0). A headed line stays live only when both are equal: its heads are sized from width.
   static bool ArrowAxisScales(const float m[6], float x0, float y0, float x1, float y1, float& axial, float& perpendicular);
   static int SplitSegment(Shape& s, int seg, float t);
   static void SubdividePath(Shape& s);
   static void DeformShape(Shape& s, int mode, float amount, float freq);
   // Layer > Combine Shapes with 2+ vector layers: the lower layers' items move into the top one (mapped through both
   // layers' transforms, taking its fill and stroke); the bottom layer's items keep their ops, every item above takes
   // `op`. Non-vector ids are ignored. Returns the kept layer's id, or 0 with nothing changed (under two vector layers,
   // a locked one, a transform that cannot be inverted, an SVG item that would need a turn).
   int CombineShapeLayers(const std::vector<int>& ids, int op);
   // ---- vector tools (ai-tools Block 2) ----------------------------------
   // A point list fitted with cubic Beziers (Schneider) within `tol` px; turns sharper than cornerDeg stay corners.
   static void FitPath(const std::vector<float>& xy, bool closed, float tol, float cornerDeg, std::vector<float>& pts,
                       float window = 0.0f);   // window: px each side a corner is judged over, 0 = from tol
   // Path > Simplify: the same outline with fewer anchors, within `tol` px. False when it would not drop any.
   static bool SimplifyShape(Shape& s, float tol);
   static constexpr float kSimplifyCornerDeg = 50.0f;
   // The farthest any of the points lies from the item's outline, px.
   static float OutlineDistance(const Shape& s, const std::vector<float>& xy);
   // Shape Snap: a drawn stroke (box px) recognised as a clean item; `exact` makes it regular / upright.
   enum SnapKind { kSnapNone = 0, kSnapLine, kSnapArc, kSnapEllipse, kSnapTriangle, kSnapRect, kSnapPolygon, kSnapStar };
   static int SnapStroke(const std::vector<float>& xy, bool exact, Shape& out);
   // Vector bucket: the region the layer's lines close round the doc point becomes a filled path under them; gaps
   // up to `gap` px count as closed. False when the click is outside every closed region.
   bool VectorFill(int id, float x, float y, float gap, const float rgba[4]);
   static constexpr float kVectorFillGridMax = 2048.0f;
   static constexpr float kVectorFillGap = 4.0f;   // the bucket's default: gaps this wide still close a region
   // Image Trace (VTracer-style): pixels to filled paths, biggest first so the stack shows no gaps.
   enum TraceMode { kTraceColour = 0, kTraceBw, kTraceLineArt };
   struct TraceOpts
   {
      int mode = kTraceColour;
      int colours = 16;       // colour mode: palette size
      float threshold = 128;  // B&W and line art: luminance below this is ink
      int speckle = 4;        // regions smaller than this many px are dropped
      float corner = 60;      // degrees: sharper turns stay corners
      float tol = 1.0f;       // curve fit, px
   };
   static constexpr int kTraceColoursMax = 64;
   static constexpr int kTraceShapesMax = 20000;
   static constexpr float kTraceCornerDeg = 60.0f;
   static int TracePixels(const uint8_t* rgba, int w, int h, const TraceOpts& o, std::vector<Shape>& out);
   // The layer drawn alone, traced into a new vector layer above it; the new id, 0 when nothing traced.
   int TraceLayer(int id, int frameId, const TraceOpts& o);
   // Paths (Photoshop's Paths panel): outlines kept in the document in document px, not drawn. The Work
   // Path is the unnamed scratch one that Make Work Path writes; Save Path names it. Each path is kPath items applied
   // in order by their op (a hole is a kSubtract item after the outline it cuts).
   struct DocPath { std::string name; std::vector<Shape> subs; };
   static constexpr const char* kWorkPath = "Work Path";
   static constexpr float kWorkPathTol = 2.0f;            // Make Work Path's tolerance, px (Photoshop's default)
   static constexpr float kPathCoordMax = 1.0e6f;         // anchors past this many px are refused
   const std::vector<DocPath>& Paths() const { return mPaths; }
   const DocPath* FindPath(const std::string& name) const;
   bool SetWorkPath(std::vector<Shape> subs);             // replaces the Work Path; false when empty or out of range
   bool RenamePath(const std::string& from, const std::string& to);   // Save Path is a rename of the Work Path
   bool DeletePath(const std::string& name);
   bool SetClippingPath(const std::string& name);         // "" clears; the Work Path cannot clip
   const std::string& ClippingPath() const { return mClipPath; }
   bool MakeWorkPathFromSelection(float tol = kWorkPathTol);
   bool MakeWorkPathFromLayer(int id);                    // a vector layer's items, holes kept
   bool TransformPath(const std::string& name, const float m[6]);   // x' = m0 x + m1 y + m2, y' = m3 x + m4 y + m5
   // The path as a document-sized mask (bottom row first, 0..255); false when it covers nothing.
   bool PathMask(const DocPath& p, std::vector<uint8_t>& out, float feather, bool aa);
   bool PathToSelection(const std::string& name, int op, float feather, bool aa);
   // Fill / Stroke Path on a paint layer, kept inside the selection when there is one.
   bool FillPath(const std::string& name, int id, const float rgb[3], float opacity, float feather);
   bool StrokePath(const std::string& name, int id, const BrushEngine::Brush& b, bool simulatePressure);
   // Convert to Shape: a new vector layer above `above` holding the path, filled; 0 without that path.
   int PathToShapeLayer(const std::string& name, int above, const float rgba[4]);
   // An inline path (a Pen path still being drawn) as a shape layer; the Work Path stays unless consumeWorkPath.
   // 0 when the path is empty or a subpath has under two anchors.
   int ShapesToShapeLayer(const std::vector<Shape>& subs, int above, const float rgba[4], bool consumeWorkPath);
   static void PathPolylines(const DocPath& p, std::vector<std::vector<float>>& lines, std::vector<int>& ops);
   static void PolygonMask(const std::vector<float>& xy, int w, int h, std::vector<uint8_t>& out, bool aa);
   static void FeatherMask(std::vector<uint8_t>& a, int w, int h, float radius);
   static void CopyShapeStyle(const Shape& from, Shape& to);   // fill and stroke, not geometry or op
   // The items as an SVG document (Convert to Sketch node, Copy SVG).
   std::string ToSvg(const Layer& l);
   // An SVG file's text as one item filling (or fitting) the document; false on a parse error.
   bool ImportSvg(int id, const std::string& svgText);
   // SVG as editable pen paths (Scene2DSvgEdit.cpp, the agent's `path` / `svg` ops). One item per drawable element,
   // its subpaths after the first cutting holes (Xor). Points in the SVG's own px (viewBox mapped), y down.
   struct SvgItem
   {
      std::string name;
      std::vector<Shape> shapes;
   };
   static bool PathDataToShapes(const std::string& d, std::vector<Shape>& out, std::string* err = nullptr);
   static bool SvgToItems(const std::string& svg, std::vector<SvgItem>& out, float& w, float& h, std::string* err = nullptr,
                          int* skipped = nullptr);
   // A new vector layer above `above` holding the shapes, given in document px. One commit; 0 when empty.
   int AddPathLayer(const std::vector<Shape>& docShapes, int above, const std::string& name = std::string());
   // Each element a vector layer, grouped when more than one: doc px = (x, y) + svg px * scale. The group's id (or
   // the one layer's), 0 with err set.
   int ImportSvgEditable(const std::string& svg, int above, float x, float y, float scale, std::string* err = nullptr,
                         int* skipped = nullptr);
   // The agent surface (ai-tools.md 3.1, 3.6). Limits keep one batch one readable undo step and one frame's work.
   static constexpr size_t kAgentCalls = 256, kAgentPoints = 40000, kAgentAdds = 64, kAgentText = size_t(1) << 20;
   static constexpr int kAgentLookMin = 32, kAgentLookDefault = 768, kAgentLookMax = 2048;
   static constexpr float kAgentStrokeMax = 1000.0f;                     // a path's stroke width, px
   static constexpr float kAgentDepthLo = 0.5f, kAgentDepthSoft = 0.05f;  // Depth Select: the near half, a soft edge
   // `look`: the picture (layer 0) or one layer, cropped to [x0, x1) x [y0, y1) document px and box-filtered to at most
   // maxSide a side; RGBA, rows top first. scale = output px per document px.
   bool AgentLook(int layer, int x0, int y0, int x1, int y1, int maxSide, int frameId, std::vector<uint8_t>& img, int& w, int& h,
                  float& scale);
   // Two looks the same size: the changed box in image px (box[2], box[3] exclusive) and the mean change 0..1. False
   // when no pixel moved past the noise floor.
   static bool AgentLookDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int w, int h, int box[4], double& mean);
   // A text's raster size (the box a text layer has), cached.
   bool TextSize(const Layer& l, int& w, int& h);
   // Type on / in a path, vertical type and Warp Text (Scene2DType.cpp).
   enum TypePathError { kTypePathOk = 0, kTypePathNoPath, kTypePathNotFinite, kTypePathTooManyAnchors };
   static constexpr int kTypePathAnchorsMax = 4096;
   static constexpr int kWarpStyleCount = 17;          // 0 none, 1 .. 15 Photoshop's Warp Text styles, 16 Cylinder
   static const char* WarpStyleName(int style);
   // (u, v) in -1 .. 1 (v down) through the style; false for style 0. aspect = box height / width (round styles).
   static bool WarpStyleMap(int style, float bend, float hd, float vd, bool vert, float& u, float& v, float aspect = 1.0f);
   static bool UsesGlyphType(const Layer& l) { return l.typeMode != 0 || l.vertical; }
   // A new text layer on (inside = false) or in a document path; 0 with err set when the path will not do.
   int AddTypeOnPath(const std::string& path, const std::string& text, bool inside, int above, int* err = nullptr);
   // Area type inside a vector layer's outline, holes kept (PhotoCraft type.fillPath with a shape); the Work Path stays.
   int AddTypeInShape(int shapeLayer, const std::string& text, int above, int* err = nullptr);
   int AttachTextToPath(int id, const std::string& path, bool inside);   // TypePathError
   int SetTypePath(int id, std::vector<Shape> subs);                    // TypePathError; the path in the text's px
   bool ReleaseTypePath(int id);   // on a path -> point text, in a path -> box text over the path's bounds
   bool SetVerticalType(int id, bool vertical);
   // The type path's length (px, the text's px); 0 without one.
   double TypePathLength(const Layer& l);
   // Type on a path: start and end along it (px; end < 0 = the path's end) and the direction. A value up to the length
   // as a float rounds to the canonical length (never past the path); beyond it, or start past end, is refused.
   bool SetPathPlacement(int id, float start, float end, bool flip, std::string* err = nullptr);
   // Move one anchor (and its handles) of the vector mask (typePath false) or the type path, in the path's own px.
   bool MovePathAnchor(int id, bool typePath, int sub, int anchor, float dx, float dy);
   // Box text: top left x y and size w h; a value that is not finite counts as 0, sizes clamp to 1 .. FLT_MAX.
   bool ApplyTextBox(int id, const double box[4], float* outW = nullptr, float* outH = nullptr);
   // Convert to Paragraph Text (a box that fits the lines, no new wraps) / Convert to Point Text, the ink kept in place.
   bool ConvertTextKind(int id, bool paragraph);
   int LastHardenedWraps() const { return mLastHardened; }   // soft wraps the last Convert to Point Text made line breaks
   // The history name for a new type layer from the Type tool.
   static const char* NewTypeLayerName(bool mask, bool vertical);
   bool SetWarpText(int id, int style, float bend, float hd, float vd, bool vert);
   // A paint layer pulled through a warp style: one 12 x 12 mesh warp, one undo step.
   bool WarpLayerStyle(int id, int style, float bend, float hd, float vd, bool vert);
   bool MakeWorkPathFromText(int id);   // the glyphs as the Work Path, in document px
   // The glyphs as path anchors (x y inX inY outX outY) in the text's px about its anchor, before Warp Text.
   bool TypeGlyphAnchors(const Layer& l, std::vector<std::vector<float>>& out);
   // The bounds of a text layer's type path, document px; false when it has none.
   bool TypePathBounds(const Layer& l, float& x0, float& y0, float& x1, float& y1);
   static std::string EscapeToken(const std::string& s);
   static std::string UnescapeToken(const std::string& s);

   // Selection: one per document, document-sized, kept in the doc text (undo and save carry it).
   enum SelOp { kSelNew = 0, kSelAdd, kSelSub, kSelIntersect };
   void SelectRect(float x0, float y0, float x1, float y1, int op, float feather, bool ellipse, bool aa = false);
   void SelectPolygon(const std::vector<float>& xy, int op, float feather, bool aa = false);
   // Type Mask (Photoshop's Horizontal / Vertical Type Mask): text layer `textLayer`'s glyphs become the selection, combined
   // by `op`, and the layer goes. The glyphs are not cut at the canvas: what lies past an edge is kept (SelApron). Text with
   // no glyphs selects nothing (Add / Subtract keep the earlier selection, New / Intersect clear it).
   bool TypeMaskSelect(int textLayer, int op, std::string* err = nullptr);
   void SelectEllipse(float x0, float y0, float x1, float y1, int op, float feather, bool aa);   // Photoshop's measured edge   // aa: 1 px coverage edge (Photoshop's Anti-alias)
   void SelectWand(float x, float y, int tolerance, bool contiguous, int op, bool sampleAll, int layerId);
   void SelectAll();
   void Deselect();
   void InvertSelection();
   // Select > Transform Selection: the selection outline (not the pixels) scaled by sx, sy (1 = as is) and turned `deg`
   // clockwise about its bounds' centre, then moved dx, dy document px (y down); soft edges resampled bilinearly.
   // False when there is no selection.
   bool TransformSelection(float sx, float sy, float deg, float dx = 0.0f, float dy = 0.0f);
   void ShiftSelection(float dx, float dy);   // the marquee moves by whole pixels
   // 0 expand, 1 contract, 2 smooth (rounds corners, drops specks), 3 border (a ring px wide on the edge).
   void ModifySelection(int op, int px);   // 0 expand, 1 contract, 2 smooth, 3 border, 4 feather (soft edges)
   bool HasSelection() const { return mSelAny; }
   // A text layer's auto name: its first line with any text, cut to at most `maxBytes` on a UTF-8 character
   // boundary; `cut` says whether it was shortened. Empty when the text has no visible line.
   static std::string TextName(const std::string& text, size_t maxBytes, bool* cut = nullptr)
   {
      size_t at = 0;
      std::string line;
      while (at <= text.size())
      {
         const size_t nl = text.find('\n', at);
         line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
         if (line.find_first_not_of(" \t\r") != std::string::npos || nl == std::string::npos)
            break;
         at = nl + 1;
      }
      if (line.find_first_not_of(" \t\r") == std::string::npos)
         line.clear();
      if (cut != nullptr)
         *cut = line.size() > maxBytes;
      if (line.size() > maxBytes)
      {
         size_t n = maxBytes;
         while (n > 0 && ((unsigned char)line[n] & 0xC0) == 0x80)   // never split a multi-byte character
            n--;
         line.resize(n);
      }
      return line;
   }
   // Photoshop's duplicate names: "Layer" -> "Layer copy" -> "Layer copy 2" -> "Layer copy 3".
   static std::string CopyName(const std::string& name)
   {
      const std::string tag = " copy";
      if (name.size() >= tag.size() && name.compare(name.size() - tag.size(), tag.size(), tag) == 0)
         return name + " 2";
      const size_t sp = name.find_last_of(' ');
      if (sp != std::string::npos && sp + 1 < name.size() && sp >= tag.size() &&
          name.compare(sp - tag.size(), tag.size(), tag) == 0 &&
          name.find_first_not_of("0123456789", sp + 1) == std::string::npos && name.size() - sp - 1 < 9)
         return name.substr(0, sp + 1) + std::to_string(std::stoi(name.substr(sp + 1)) + 1);
      return name + tag;
   }
   // The selection as the CPU holds it (document px, bottom row first, 0..255), and whether a selection-brush stroke
   // is live on the GPU (then the CPU copy is behind until the stroke ends).
   const std::vector<uint8_t>& SelectionPixels() const { return mSel; }
   bool SelectionStrokeLive() const { return mStroke.Active() && mPaintTarget == 2; }
   // Delete / fill: the selected pixels of a paint layer (all of it with no selection) cleared, or covered with a colour.
   bool ClearPixels(int id);
   bool FillPixels(int id, const float rgb[3], float opacity);
   // Layer > Offset: moves a paint layer's pixels dx right, dy down inside its surface. Wrap folds what leaves one
   // edge back in on the other (seamless tiles); without it the uncovered strip turns transparent. Masks stay put.
   // False when there is nothing to move or the pixels are locked.
   bool OffsetPixels(int id, int dx, int dy, bool wrap);
   // Quick mask: Bucket and Gradient aimed at the selection itself (values 0..1).
   bool BucketSelection(float x, float y, float value, int tolerance, bool contiguous);
   bool GradientSelection(float ax, float ay, float bx, float by, float va, float vb, int kind);
   // Saved selections (named, kept in the document).
   std::vector<std::string> SavedSelections() const;
   void SaveSelection(const std::string& name);
   bool LoadSelection(const std::string& name, int op);
   void DeleteSavedSelection(const std::string& name);
   // Live textures this document holds (leak check).
   int LiveTextures() const;
   bool SelectionBounds(float lo[2], float hi[2]) const;
   // The whole selection's box in document px (x1/y1 past the end), the part moved off the canvas too.
   bool SelectionExtent(int& x0, int& y0, int& x1, int& y1) const;
   float SelectionAt(int x, int y) const;   // 0..1, document px
   // Marching ants for the selection (or the red quick-mask tint), a document-sized overlay; 0 = none.
   unsigned SelectionOverlay(float time, bool quickMask);
   unsigned SelectionTexture();             // the selection as a grey texture, 0 = none
   bool quickMask = false;                  // Q: the selection shows red and the brush paints it

   bool panelOnly = false;           // lives in the 2D View panel until Convert to node
   int soloLayer = 0;                // panel only, not saved: Alt-click eye

   // INode
   unsigned int GetOutputTexture() override { return GLUtil::FboTexture(mOut); }
   // Output 0 is the comp; then one output per layer marked output, in id order.
   unsigned int GetOutputTexture(int index) override;
   int OutputCount() const override;
   const char* OutputLabel(int index) const override;
   std::vector<int> OutputLayers() const;
   int GetOutputWidth() const override { return mOut.w > 0 ? mOut.w : mDoc.w; }
   int GetOutputHeight() const override { return mOut.h > 0 ? mOut.h : mDoc.h; }
   void CookIfNeeded(int frameId) override;
   unsigned long long TextureRevision() const override { return mRevision; }
   void VisitParams(ParamVisitor& v) override
   {
      v.Text("doc", mText);
      if (mText != mParsedText || mTextRev != mParsedRev)
         mTextRev++;
      static const char* kKeys[kDrives] = { "driveA", "driveB", "driveC", "driveD" };
      for (int i = 0; i < kDrives; i++)
         v.Float(kKeys[i], drive[i]);
   }
   float drive[kDrives] = { 0, 0, 0, 0 };   // node knobs, modulatable
   float AdjAmount(const Layer& l) const;
   // No inputs: a bypassed Scene 2D is transparent (BypassSource nullptr).

   // Milliseconds of the last cook, for the status bar.
   float CookMs() const { return mCookMs; }

   // A pixel layer from top-down RGBA at (x, y), under `parent` or above layer `above`; its id.
   int AddFileLayer(int parent, const std::string& name, int x, int y, int w, int h, const std::vector<uint8_t>& rgba, int above = 0);
   // Export one layer (PhotoCraft layer.exportAs): the layer alone trimmed to its pixels, scaled by scalePct (1..1000) with
   // resample "nearest", "bilinear" or "bicubic" (exact spelling), written as a PNG. Never edits the document. False with
   // *err naming the bad part ("resample", "scale", "layer", "empty", "write").
   bool ExportLayerPng(int id, const std::string& path, int scalePct, const std::string& resample, std::string* err = nullptr,
                       int* outW = nullptr, int* outH = nullptr);
   // rgba (top row first, straight alpha) resized to nw x nh: method 0 nearest, 1 bilinear, 2 bicubic, 3 Lanczos (3 lobes,
   // for enlargement); 1-3 filter premultiplied values.
   static std::vector<uint8_t> ResampleRgba(const std::vector<uint8_t>& rgba, int w, int h, int nw, int nh, int method);
   // Unsharp Mask on straight RGBA in place, as the unsharpmask effect: a Gaussian (sigma = radius, reach ceil(3 sigma),
   // edges held) of premultiplied values, each colour pushed from the blur by amount (1 = 100%); alpha and clear pixels kept.
   static void UnsharpRgba(std::vector<uint8_t>& rgba, int w, int h, float amount, float radius);
   // Preserve Details for one paint layer: its pixels to nw x nh by Lanczos, then the 30% Unsharp Mask of radius
   // 0.6 x scale (PhotoCraft resample.rs preserve_details). False (nothing changed) when it is not a plain paint layer.
   bool PreserveDetailsLayer(int id, int nw, int nh);
private:
   RunStyle mDefaultType;
   bool mDefaultTypeSet = false;
   std::vector<std::string> mTypeWarnings;
   int mLastHardened = 0;
   void Parse();
   void Serialize();
   const Layer* FindConst(int id) const;
   bool EnsureShaders();
   struct Pair
   {
      GLUtil::Fbo f[2];
      int cur = 0;
      unsigned int Tex() const { return f[cur].tex; }
   };
   Pair& PairAt(int depth);
   void Clear(Pair& p, const float rgba[4]);
   // Composites `l` (any kind) onto `dst`; depth = dst's pool level; clipMode keeps dst's alpha.
   void DrawLayer(const Layer& l, int depth, int frameId, float opacityMul, bool clipMode);
   // A layer with fx: drawn alone, the fx built round it, then blended as one.
   void DrawFx(const Layer& l, int depth, int frameId, float opacityMul, bool clipMode);
   bool EnsureFxShaders();
   // 3D runs: the pair at `depth` gets a depth buffer; layers then hide behind nearer ones.
   bool BeginDepth(int depth);
   void EndDepth(int depth);
   std::vector<const Layer*> ListOf(int parent);   // collapsed groups open in place
   void DrawList(int parent, int depth, int frameId, float opacityMul);
   // One pass: tex (or a fill) placed by `inv` (document px -> box uv), blended onto PairAt(depth).
   struct PassArgs
   {
      unsigned int tex = 0;
      int texW = 0, texH = 0;
      int kind = 0;                 // 0 texture, 1 solid, 2 linear, 3 radial, 4 3D object (document size, premultiplied)
      float inv[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };   // document px -> box px (homogeneous)
      float box[2] = { 1, 1 };
      float crop[4] = { 0, 0, 1, 1 };        // visible part of the box, as uv (left, top, right, bottom)
      int blend = 0;
      float opacity = 1.0f;
      bool clipMode = false;
      bool adjust = false;          // an adjustment layer: changes the colour under it, never the alpha
      bool nearest = false;
      bool srgb = true;             // the texture holds display colours (decode in linear mode)
      unsigned int mask = 0;
      int maskChannel = 0;
      bool maskInvert = false;
      float maskDensity = 1.0f;
      unsigned int pmask = 0;       // pixel mask, sampled with the layer
      unsigned int vmask = 0;       // vector mask, alpha
      bool vmaskInvert = false;
      float vmaskDensity = 1.0f;
      const Layer* fill = nullptr;
      const Layer* bif = nullptr;   // blend if
      float gamma = 1.0f;           // blend gamma / 2.2: colours raised to this while blending
      bool card = false;            // a 3D card: tested against and written to the run's depth
      unsigned int geoDepth = 0;    // kind 4 (a 3D object at document size): its hardware depth
      float geoNF[2] = { 1, 2 };    // and the near / far that depth was drawn with, document px
      float geoUv[4] = { 0, 0, 1, 1 }; // and the document uv box its picture covers (only the object's box is drawn)
      int rect[4] = { 0, 0, 0, 0 }; // pixels the layer can touch (x0, y0, x1, y1, GL rows); empty = all
      bool stable = false;          // tex holds still for the whole frame (a node's output): the pass may wait and batch
   };
   bool LayerRect(const float h[9], PassArgs& a) const;   // false: the layer is off the page
   static float BlendGammaOf(const Layer& l) { return std::fabs(l.blendGamma - 2.2f) < 1e-4f ? 1.0f : std::clamp(l.blendGamma, 0.1f, 10.0f) / 2.2f; }
   void Pass(int depth, const PassArgs& a);
   // Plain full-frame layers wait in a queue and draw up to kBatch at a time in one pass (the picture is read and
   // written once instead of once per layer). Any other use of that level's buffers (PairAt) draws the queue first.
   static constexpr int kBatch = 15;   // 16 fragment texture units (the GL 3.2 minimum), one for the picture
   bool Batchable(int depth, const PassArgs& a) const;
   void FlushQueue();
   std::vector<PassArgs> mQueue;
   int mQueueDepth = -1;
   unsigned int mBatchProgram = 0;
   bool mBatchTried = false;

   // Paint surfaces, live on the GPU, filled from the tiles the text names.
   struct Surface
   {
      GLUtil::Fbo fbo;
      std::vector<std::string> loaded;   // keys the texture holds now
   };
   Surface* SyncSurface(std::map<int, Surface>& in, int id, int w, int h, const std::vector<std::string>& keys);
   void SyncSurfaces();
   bool BucketRegion(int id, float x, float y, int tolerance, bool contiguous, bool sampleAll, std::vector<uint8_t>& region);
   void StoreTiles(Surface& s, std::vector<std::string>& keys, const int dirty[4]);
   void ResetForFile(int w, int h);
   bool DocToSurface(const Layer& l, int target, float x, float y, float& sx, float& sy, float& scale);
   bool CamSource(int id, const CamParams& p, std::vector<uint8_t>& src, std::vector<uint8_t>& own, std::string* err);
   std::vector<std::array<float, 6>> SurfaceMirrors(const Layer& l, int target);
   bool EnsurePaintShaders();
   void UploadSelection();
   void ApplyFill(Surface& s, int sw, int sh, const Layer& l, unsigned coverage, const float colA[4], const float colB[4],
                  int kind, const float p0[2], const float p1[2], float opacity);
   std::map<int, Surface> mSurfaces, mMasks, mFxMasks;
   bool StoreFilterMask(int id, const std::vector<uint8_t>& was, std::vector<uint8_t> next);
   std::map<int, std::vector<std::string>> mUndoTiles;   // the Undo brush's source per paint layer
   bool mSourceAll = true;          // the source is each layer as it is (no state): every layer has one
   std::set<int> mSourceIds;        // layers the source state holds
   SourceLack mSourceLack;          // what a layer the state does not hold paints from
   GLUtil::Fbo mLackSurf;           // that, laid out on the layer being painted
   std::string mHistoryRefusal;
   // The surface the History Brush reads for layer `l`; nullptr refuses (mHistoryRefusal says why).
   const GLUtil::Fbo* HistorySourceSurface(const Layer& l);
   std::map<int, Surface> mUndoSurf;
   std::map<int, Surface> mWarpMaskFrom;   // mesh warp: each layer's pixel mask as the warp began
   GLUtil::Fbo mWarpSel;                   // mesh warp: the selection laid on the warped surface
   unsigned long long mWarpSelKey = 0;
   std::vector<Snapshot> mSnapshots;
   int mNextSnapId = 1;
   bool mRemoveUsedAi = false;
   bool RemoveWithAi(std::vector<uint8_t>& px, int w, int h, const std::vector<uint8_t>& hole);
   int PushSnapshot(const std::string& name, const std::string& text);
   int mHistorySrc = -1;
   long long mHistorySrcDepth = -1;
   int mSaveSnapId = 0;   // the snapshot the last save made (SnapshotOnSave)
   bool mFirstSnapDone = false;
   void SourceFromText(const std::string& text);
   GLUtil::Fbo mPattern;
   std::vector<uint8_t> mPatternCpu;   // the same tile, rows as the surface holds them (Impressionist samples it per dab)
   uint64_t mPatternKey = 0;
   unsigned mWarpProgram = 0;
   // CPU-rastered layers (vector, text) and vector masks, re-rastered when their key changes.
   struct Raster
   {
      unsigned tex = 0;
      int w = 0, h = 0;
      unsigned long long key = 0;
      // While one shape is being drawn: every shape under it, rasterised once (plutovg ARGB), and the
      // picture so far; each frame only the last shape's box is redrawn and uploaded.
      std::vector<uint8_t> base, work;
      unsigned long long baseKey = 0;
      int dirty[4] = { 0, 0, 0, 0 };
   };
   Raster* SyncRaster(std::map<int, Raster>& in, const Layer& l, bool mask);
   void SyncRasters();
   std::map<int, Raster> mVec, mVMasks;
   // gw, gh: the size before Warp Text (the box the warp maps from). cw, ch: the OS text's canvas (a sharper copy lays
   // out in k times it); blank: nothing was drawn.
   struct TextBox
   {
      unsigned long long key = 0;
      int w = 0, h = 0, gw = 0, gh = 0;
      int cw = 0, ch = 0;
      // iw, ih: the ink cut from the canvas, before Offset X / optical padding (a sharper copy matches k times it).
      int iw = 0, ih = 0;
      bool blank = false;
      std::vector<uint8_t> rgba;
   };
   void GlyphTypeRaster(const Layer& l, TextBox& tb, float k = 1.0f, const TextBox* base = nullptr);
   void WarpTypeRaster(const Layer& l, TextBox& tb);
   void PlatformTypeRaster(const Layer& l, const std::vector<TextRun>& runs, bool styled, float runMax, TextBox& tb, float k = 1.0f,
                           const TextBox* base = nullptr, float typeK = 0.0f);
   // Live type (Photoshop's type layer): a text layer scaled up is drawn again from the font at its shown size, not
   // its 1x picture stretched. The 1x raster (mTextBoxes) stays the layer's box for picking, masks and layout; this
   // copy, k px per box px, is what the compositor shows. Null when the layer is at 1x or smaller.
   const TextBox* SharpTextBox(const Layer& l, float& k);
   std::map<int, TextBox> mTextSharp;
public:
   enum TypeAA { kTypeAASmooth = 0, kTypeAANone, kTypeAASharp, kTypeAACrisp, kTypeAAStrong, kTypeAACount };
   static const char* TypeAALabel(int mode);
   // Live type: how much finer than its box a text layer is drawn (1 at 1x or smaller; its scale rounded up to a
   // quarter octave, at most kSharpTypeMax). The raster's own size bounds can lower it further.
   static constexpr float kSharpTypeMax = 16.0f;
   static float SharpTypeScale(const Layer& l);
   // The size of the texture a text layer shows (its sharper copy when scaled up, else its box); false when none.
   bool TextShownSize(int id, int& w, int& h);
   // Shapes a type raster's edge coverage by the anti-alias mode (straight RGBA; opacity is the text's own alpha).
   static void ShapeTypeEdges(int mode, float opacity, std::vector<uint8_t>& rgba);
private:
   int ShapesLayerFromText(int id, int preW, int preH, std::vector<Shape> shapes);
   std::map<int, TextBox> mTextBoxes;
   BrushEngine::Stroke mStroke;
   ArtOptions mArtOpt;
   struct ArtStroke
   {
      bool on = false;
      int id = 0, w = 0, h = 0;
      int style = 0;
      float area = 0, tolerance = 0, size = 0, hardness = 1, opacity = 1, flow = 1;
      bool lockTransparent = false;
      uint32_t seed = 0;
      std::vector<float> pts;          // surface px, rows from the bottom
      std::vector<uint8_t> sel;        // the selection on the surface (empty: none)
      size_t stamped = 0;              // dabs already painted
      GLUtil::Fbo src;                 // the History source on this surface
      int dirty[4] = { 0, 0, 0, 0 };
   } mArt;
   bool BeginArt(int id, const BrushEngine::Brush& b, float sx, float sy, const GLUtil::Fbo& src);
   void ArtStamp(bool final);
   void EndArt();
   int mPaintId = 0, mPaintTarget = 0;
   BrushEngine::Brush mPaintBrushIn;   // the brush BeginPaint was given (before its own scaling)
   // Background erase with Contiguous: the surface before the stroke and the stroke's path in surface pixels.
   std::vector<uint8_t> mCloneExt;   // clone source from another document (top-down)
   int mCloneExtW = 0, mCloneExtH = 0;
   std::vector<uint8_t> mBgSnap;
   std::vector<float> mBgPts;
   void BgContiguousRestore(GLUtil::Fbo& fbo, int dirty[4]);
   struct SkinStroke
   {
      bool on = false;
      float lx = 0, ly = 0, carry = 0, screen = 20.0f, spacing = 0.15f, texels = 1.0f;
      float seed = 1.0f;
   } mSkinStroke;
   void SkinDab(const Layer& l, float x, float y, float pressure, bool skipMain = false);
   unsigned long long SkinRevision(const Layer& l) const;
   std::vector<uint8_t> mSel;          // document px, bottom row first, 0..255
   std::vector<uint8_t> mSelLast;      // what the last Deselect dropped (Reselect)
   std::vector<uint8_t> mLiveSel, mLivePic;   // a live dialog's selection before it and picture (bottom row first)
   bool mLiveSelAny = false;
   std::vector<uint8_t> mLiveZone;    // Refine Edge Brush strokes (bottom row first, 0..255)
   float mLiveZoneR = 0.0f;           // the widest brush that painted it, px
   bool mLiveRefineOn = false;        // Select and Mask is previewing: CombineSelection edits mLiveSel
   bool mLiveBaseChanged = false;     // ... and did: the panel redraws the preview
   bool mQuickDisc = false;           // Quick Select has no picture to read: dabs are the disc alone
   std::vector<float> mLiveDepth;     // the live picture's depth (bottom row first), empty until it arrives
   std::vector<float> mLiveFocus;     // Focus Area's sharpness map of the live picture, made for mLiveFocusNoise
   float mLiveFocusNoise = -1.0f;
   GLUtil::Fbo mMaskView;             // MaskViewTexture's overlay, made for mMaskViewKey
   size_t mMaskViewKey = 0;
   // The document-sized picture a selection command reads (bottom row first): the paint layer, or the composite.
   bool ReadSelectPicture(bool sampleAll, int layerId, std::vector<uint8_t>& px);
   uint64_t mLiveDepthKey = 0;        // 0 = not asked yet
   void LiveCombine(std::vector<uint8_t>& region, bool invert, int op);
   struct AiWait
   {
      bool on = false;
      uint64_t key = 0;
      int w = 0, h = 0, op = 0;
      bool box = false;
      float p[4] = { 0, 0, 0, 0 };
      std::vector<uint8_t> guide;      // Select Subject: the matting mask (bottom row first) SAM must agree with
   } mAiWait;                          // a SelectObjectAi prompt waiting for its picture's analysis
   struct SubjectResult { bool ok = false; std::vector<uint8_t> mask; };
   std::future<SubjectResult> mSubjectJob;
   int mSubjectW = 0, mSubjectH = 0, mSubjectOp = 0;
   std::shared_ptr<const std::vector<uint8_t>> mSubjectPx;   // the picture it ran on, bottom row first
   bool AiDecodeApply(uint64_t key, int w, int h, const float p[4], bool box, int op, const std::vector<uint8_t>* guide = nullptr);
   bool SubjectLanded();
   bool AiSelectStep();   // AiSelectPoll before a Mask All Objects run is finished
   // The selection as tile keys, written into the doc text so undo and save carry it ("-" empty, "+" full).
   struct SelStore { std::string name; int w = 0, h = 0; std::vector<std::string> keys; };
   SelStore mSelStore;
   std::vector<SelStore> mSelSaved;
   std::vector<DocPath> mPaths;       // Paths panel, document px; saved in the doc text
   std::string mClipPath;             // the saved path export clips to, "" none
   // Off-canvas selection (PhotoCraft selection_off_canvas): a marquee moved past the edge keeps the part outside,
   // so moving it back brings it back; Add and Subtract keep that part, New and Intersect drop it. The apron holds
   // the whole selection top down in document px (x0/y0 may be negative) and mSel stays its on-canvas crop. It
   // holds only while that crop is mSel: any other change to the selection drops it. Kept within one canvas of
   // the edge on each side.
   struct SelApron { int x0 = 0, y0 = 0, w = 0, h = 0; std::vector<uint8_t> a; };
   struct ApronStore { int x0 = 0, y0 = 0, w = 0, h = 0; std::vector<std::string> keys; };
   SelApron mSelApron;
   struct MaskTo { int id = 0; std::vector<uint8_t> sel; bool any = false; SelApron apron; } mMaskTo;   // Mask All Objects: its layer and the selection to put back
   ApronStore mSelApronStore;
   bool ApronMatches() const;
   SelApron ApronOrCanvas() const;           // the apron, or the on-canvas selection as one
   void SetSelectionFromApron(SelApron ap);  // trims it, crops mSel from it, drops it when it fits the canvas
   bool TextCoverage(int id, SelApron& out);
   void ClearPaintOffCanvas();   // paint layers: clear surface pixels that fall wholly outside the canvas   // a text layer's glyph alpha in document px (top row first), uncut
   void StoreSelection();
   // The document changed size: the selection moves by (dx, dy) into a w x h frame (Canvas Size, Crop), or goes.
   void ReframeSelection(int w, int h, int dx, int dy);
   void ReleaseOrphanClips();
   // Clip groups follow layers as they are added, moved and deleted (Photoshop, measured in PhotoCraft
   // clip_group.rs): read before the move, settled after.
   struct ClipsBefore
   {
      std::vector<int> moving, clipped, left;
      std::vector<std::pair<int, std::vector<int>>> groups;
   };
   std::vector<int> ClipGroupOf(int id);
   ClipsBefore ReadClips(const std::vector<int>& moving);
   void SettleClips(const std::vector<int>& placed, const ClipsBefore& before);
   void RestoreSelection();
   bool mSelAny = false, mSelDirty = false;
   GLUtil::Fbo mSelTex, mSelOverlay, mSelScratch, mCloneSrc;
   unsigned long long mSelTexGen = 0, mSelOverlayGen = 0;
   unsigned mSelOverlaySrc = 0;
   bool mSelOverlayQuick = false;
   GLUtil::Fbo mBrushFrozen[3];   // node brush sources as they were when the stroke started
   int mStrokeSampledTip = 0;     // the stroke's Define Brush Preset tip (BrushEngine::AddSampledTip), 0 none
   GLUtil::Fbo mEff[2];           // effect stack ping-pong, document size
   unsigned mEffMixProgram = 0, mLutTex = 0;
   std::string mLutPath;
   int mLutSize = 0;
   GLUtil::Fbo mShBlur[2];         // Shadows / Highlights: the blurred luminance
   void DrawEffects(const Layer& l, int depth, int frameId, float opacityMul, bool clipMode);
   bool EffMix(int ping, unsigned base, unsigned fx, unsigned mask, float opacity, int blend, bool toMask);
   unsigned long long EffectsHash(const Layer& l, int frameId);
   // Effect stack cache, by layer id. The effects run on the layer drawn alone, so their result depends only on the
   // layer and the stack, never on what is under it: `done` is the stack's finished picture, reused while neither
   // changes (another layer animating, the transport playing, a layer above being moved), and `pivot` is the picture
   // going into effect `pivotAt` (the one being edited), so dragging one effect's control reruns that effect and the
   // ones after it instead of the whole stack. `prefix` is the last run's key going into each effect, then the end.
   struct EffCache
   {
      GLUtil::Fbo done, pivot;
      unsigned long long doneKey = 0, pivotKey = 0;
      int pivotAt = -1;
      std::vector<unsigned long long> prefix;
   };
   std::map<int, EffCache> mEffCache;
   // One effect's key: its lines in the text plus what lives on its node; volatile when it changes by itself
   // (animated, time-driven, waiting on a model) and must rerun every frame.
   unsigned long long EffectKey(const Layer& l, size_t index, bool& isVolatile);
   void PruneEffCache();
   unsigned mLumaBlurProgram = 0;
   bool BindLookup(const std::string& path);
   unsigned BlurLuma(unsigned src, float radius);
   void ApplyBrushSources(BrushEngine::Brush& brush, bool snapshot);
   unsigned mFillProgram = 0, mAntsProgram = 0, mResampleProgram = 0;
   int mGradExtend = 0;          // the next ApplyFill's gradient extend and dither (Gradient sets, then clears)
   bool mGradDither = false;
   int mGradMethod = 0;          // the next ApplyFill's gradient method (1 Smooth's measured curves, else straight)
   bool mPaintTried = false;
   unsigned long long mPaintEdits = 0;   // bumps when a surface changes outside a stroke

   std::vector<Layer> mLayers;
   Document mDoc;
   int mNextId = 1;
   std::string mText;
   std::string mParsedText;
   unsigned long long mTextRev = 1;
   unsigned long long mParsedRev = 1;

   std::deque<Pair> mPool;   // deque: a deeper level never moves the ones in use
   // Depth buffers per pool level (attachment 1 of both FBOs), and the level a 3D run is on.
   struct DepthBufs
   {
      unsigned tex[2] = { 0, 0 };
      int w = 0, h = 0;
   };
   std::map<int, DepthBufs> mDepth;
   int mDepthLevel = -1;
   // Layer fx scratch: blurred alpha (two ping-pong), the finished layer.
   GLUtil::Fbo mFxBlur[2], mFxBlur2[2], mFxOut, mFxExtra, mFxMore[2];
   unsigned mBlurProgram = 0, mFxProgram = 0, mFxCombineProgram = 0;
   bool mFxTried = false;
   // Adjustment layers: the picture below, changed, ready for the layer's normal pass.
   GLUtil::Fbo mAdjFbo;
   // Lens Blur's depth of the picture below each Lens Blur layer (ai-tools.md 1.7), by layer id. Asked for once
   // (Depth Anything on the AiSelect worker); the layer draws nothing new until it lands. Rows bottom first.
   struct LensDepth
   {
      uint64_t key = 0;
      unsigned tex = 0;
      int w = 0, h = 0;
      bool pending = false, failed = false;
   };
   std::map<int, LensDepth> mLensDepth;
   unsigned LensDepthTex(const Layer& l, unsigned src, bool& wait);
   // Relief paint layers, lit; one per layer, redone each cook.
   std::map<int, GLUtil::Fbo> mRelief;
   unsigned mReliefProgram = 0;
   bool mReliefTried = false;
   unsigned ShadeRelief(const Layer& l, unsigned tex, int w, int h);
   unsigned mAdjProgram = 0;
   bool mAdjTried = false, mAdjReady = false;
   bool RunAdjust(const Layer& l, unsigned src);
   bool CookOnBelow(const Layer& l, INode* src, unsigned below);
   // 3D object layers: the object drawn by the 3D View's renderer straight through the comp camera at document size,
   // with its depth, so objects and cards hide each other per pixel. Scene2D3D.cpp.
   std::map<int, std::shared_ptr<struct Scene2DGeo>> mGeo;   // shared: the type stays incomplete here
   // The layer's object -> comp camera: GL view and projection at document size, the eye in the object's world,
   // near / far in document px. One place, so the render, the pick and the brush agree.
   struct GeoCam;
   bool GeoPlace(const Layer& l, IGeometrySource* geo, GeoCam& out);
   // A 3D object layer's outline on screen: its projected box (a turned object does not foreshorten like a card).
   bool GeometryCorners(const Layer& l, float out[8], bool needAll = false);   // needAll: false unless all 8 corners are in front of the camera
   // Renders the object; colour (premultiplied) and hardware depth at document size. False: nothing to draw.
   bool GeometryRender(const Layer& l, unsigned& color, unsigned& depthTex, float nf[2], float uv[4], int px[4]);
   GLUtil::Fbo mOut;
   std::map<int, GLUtil::Fbo> mLayerOut;          // output layers, by id
   mutable std::map<int, std::string> mOutLabels;
   bool mIsolating = false;                       // drawing one output layer: no below cache
   bool mAccOpaque = false;                       // the top-level picture is opaque: Normal layers blend in place
   unsigned int mPassProgram = 0, mFinishProgram = 0;
   bool mShaderTried = false;
   int mLastCookFrame = -1;
   unsigned long long mRevision = 1;
   unsigned long long mStamp = 0;    // what the last cook drew
   // Below cache: the top-level composite as it stood at the start of top-level entry mBelowAt, so an edit to one
   // layer redraws only it and what sits above. mKidHash is last cook's per-entry change stamp.
   GLUtil::Fbo mBelow;
   struct FillPic { unsigned tex = 0; int w = 0, h = 0; };
   std::map<std::string, FillPic> mFillPics;
   size_t mBelowAt = 0;
   unsigned long long mBelowKey = 0;
   unsigned long long mGlobalHash = 0;
   std::vector<unsigned long long> mKidHash;
   void TopHashes(const std::vector<const Layer*>& kids, std::vector<unsigned long long>& out, unsigned long long& global);
   void RefreshLineHashes();
   unsigned long long LayerOwnHash(const Layer& l, const std::unordered_map<int, unsigned long long>& lines, bool withEffects,
                                   const CompCam& cam);
   // TopHashes' parse of mText (per-layer line hashes + the document hash), reused until mTextRev
   // or the layer count changes: the text is re-scanned only on an edit, not every composite frame.
   unsigned long long mTopHashRev = 0;
   size_t mTopHashLayerCount = (size_t)-1;
   std::unordered_map<int, unsigned long long> mTopHashLines;
   std::unordered_map<int, unsigned long long> mTopHashLinesNoFx;    // the same without effect-stack lines
   std::unordered_map<unsigned long long, unsigned long long> mEffLineHash;   // (layer id << 8 | index) -> that effect's lines
   unsigned long long mTopHashDoc = 0;
   unsigned long long BelowKey(const std::vector<const Layer*>& kids, const std::vector<unsigned long long>& hashes, size_t at,
                               unsigned long long global);
public:
   static bool sBelowCache;          // tests turn it off to compare pictures
   static bool sEffCache;            // effect stack cache (tests and the bench turn it off to compare pictures)
   static bool sLensDepthAuto;       // Lens Blur asks the depth model on its own (tests turn it off: even blur)
   static bool sBatch;               // batched layer passes (tests turn it off to compare pictures)
   static bool sExport;              // drawing for an export: layers marked noExport stay out
   unsigned FillTexture(const std::string& path, int& w, int& h);   // bitmap fill layers: the picture, cached
private:
   float mCookMs = 0.0f;
};
