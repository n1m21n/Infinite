#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "INode.h"
#include "ImageCable.h"
#include "GLUtil.h"
#include "core/CurveShape.h"

// Photoshop-style curves: draggable control points per channel, evaluated into
// a 256-entry lookup texture the shader samples. The curve itself is the UI -
// sliders can't express an arbitrary tone response.
class CurvesNode : public INode
{
public:
   enum Channel
   {
      kRGB = 0,
      kRed,
      kGreen,
      kBlue,
      kChannelCount
   };

   static INode* Create() { return new CurvesNode(); }
   static const std::vector<std::string>& ChannelNames();

   ~CurvesNode() override;

   unsigned int GetOutputTexture() override { return GLUtil::FboTexture(mOut); }
   int GetOutputWidth() const override { return mOut.w; }
   int GetOutputHeight() const override { return mOut.h; }
   void CookIfNeeded(int frameId) override;
   void CookUnseen(int) override {}

   ImageCable& Input() { return mInput; }
   INode* BypassSource() override { return mInput.GetSource(); }

   using Point = CurveShape::Point;

   CurveShape& Shape(int channel) { return mShapes[channel]; }

   // Curve editing. Points are kept sorted by x; the two endpoints cannot be
   // removed, and interior points cannot cross their neighbours.
   int AddPoint(int channel, float x, float y);
   void MovePoint(int channel, int index, float x, float y);
   void RemovePoint(int channel, int index);
   void ResetChannel(int channel);

   // Curve value at x (0..1), used by both the shader LUT and the widget.
   float Evaluate(int channel, float x) const;

   // Forces the next CookIfNeeded to rebuild the LUT regardless of whether
   // any CurveShape::version changed - callers that mutate shapes through
   // something other than the wrappers above (e.g. Decode on load) still
   // bump version themselves, so this is only needed by call sites that want
   // an unconditional rebuild.
   void MarkDirty() { for (int c = 0; c < kChannelCount; c++) mLutVersion[c] = ~0ull; }

   // For the CurvesLutTest self-test: how many times RebuildLut has actually
   // re-uploaded the LUT texture, so a test can assert a no-op cook did not
   // rebuild it.
   int LutRebuildCount() const { return mLutRebuildCount; }

   int activeChannel = kRGB;
   float mix = 1.0f;

   // Straight-line-exact spline (CurveShape::exactLine). On for new nodes;
   // patches saved before the fix lack the key and keep their old curve.
   bool ExactLine() const { return mShapes[0].exactLine; }
   void SetExactLine(bool on) { for (int c = 0; c < kChannelCount; c++) mShapes[c].SetExactLine(on); }
   // Light above 1.0 survives (GLUtil::WithClampedOutput); old patches clip.
   bool headroom = true;
   void BeforeLoadParams() override { SetExactLine(false); headroom = false; }

   // Points are round-tripped as one "x0,y0;x1,y1;..." string per channel
   // rather than adding array support to ParamVisitor for a shape used by only
   // this node. Decoding runs on both save and load - on save the string was
   // just encoded from mPoints, so decoding it back is a harmless no-op.
   void VisitParams(ParamVisitor& v) override
   {
      v.Int("activeChannel", activeChannel);
      activeChannel = std::clamp(activeChannel, 0, kChannelCount - 1); // loaded unchecked; indexes mShapes
      v.Float("mix", mix);
      bool exact = ExactLine();
      v.Bool("exactLine", exact);
      SetExactLine(exact);
      v.Bool("headroom", headroom);
      static const char* kKeys[kChannelCount] = {
         "curveRGB", "curveR", "curveG", "curveB"
      };
      for (int c = 0; c < kChannelCount; c++)
      {
         std::string encoded = mShapes[c].Encode();
         v.Text(kKeys[c], encoded);
         mShapes[c].Decode(encoded);
      }
   }

private:
   bool EnsureShader();
   void RebuildLut();

   CurveShape mShapes[kChannelCount];
   // Compared against mShapes[c].version in CookIfNeeded; a mismatch means
   // the shape changed since the LUT was last built. Deliberately not reset
   // to 0 in the initializer - CurveShape::version also starts at 0 (bumped
   // once by the constructor's Reset()), so this array starts mismatched by
   // construction and mLutTex == 0 forces the first build regardless.
   unsigned long long mLutVersion[kChannelCount] = {};
   int mLutRebuildCount = 0;
   unsigned int mLutTex = 0;
   float mEndSlope[4] = { 1.0f, 1.0f, 1.0f, 1.0f }; // per LUT row, at x = 1

   ImageCable mInput;
   GLUtil::Fbo mOut;
   unsigned int mProgram = 0;
   bool mShaderTried = false;
   int mLastCookFrame = -1;

public:
   CurvesNode();
};
