#pragma once

#include <string>

#include "Geometry3DNodes.h"
#include "ImageCable.h"
#include "Modulation.h"

// Where a point of a 3D object lands in the picture a Render 3D or 3D View makes, as modulators: x and y (0..1 from
// the top left, what Text's pos x / pos y read) and whether it can be seen. Made for labels that stay on a part.
//
// The frame loop calls Solve() after every other parameter of the frame is set (ApplyModulationAndPalette), so the
// answer belongs to the frame being drawn, not to the one before. Value01() only reads it.
class ScreenPointNode : public INode, public IModulator, public ICookWarningSource
{
public:
   ScreenPointNode();
   static INode* Create() { return new ScreenPointNode(); }

   unsigned int GetOutputTexture() override { return 0; }
   int GetOutputWidth() const override { return 0; }
   int GetOutputHeight() const override { return 0; }
   void CookIfNeeded(int) override {}

   IGeometrySource* target = nullptr;
   ImageCable& RenderInput() { return mRender; }
   IGeometrySource** GeometryInputSlot(int slot) override { return slot == 0 ? &target : nullptr; }
   const char* InputLabel(int slot) const override { return slot == 0 ? "object" : "render"; }
   const std::string& CookWarning() const override { return mWarning; }

   void Solve(int frameId);

   struct Output : IModulator
   {
      float value = 0.0f;
      float Value01() override { return value; }
   };
   // Whether `m` reads a Screen Point, itself or through other modulators.
   static bool Feeds(IModulator* m, int depth = 0);

   enum Out { kX = 0, kY, kVisible, kDepth, kOutCount };
   int OutputCount() const override { return kOutCount; }
   const char* OutputLabel(int i) const override
   {
      static const char* kNames[] = { "x", "y", "visible", "depth" };
      return i >= 0 && i < kOutCount ? kNames[i] : "out";
   }
   IModulator* ModulatorOutput(int i) override { return i >= 0 && i < kOutCount ? &mOuts[i] : nullptr; }
   float Value01() override { return mOuts[kX].value; }
   bool Visible() const { return mVisible; }

   std::string part;                  // empty = the whole object; * stands for any letters
   float offsetX = 0.0f, offsetY = 0.0f, offsetZ = 0.0f;
   bool hideBehind = true;            // visible goes to 0 while something stands in front
   bool hideSelf = false;             // the object itself counts as something in front
   float fade = 0.0f;                 // beats the visible output takes to go up or down
   float depthRange = 10.0f;          // the distance that reads as 1 on the depth output

   void VisitParams(ParamVisitor& v) override
   {
      v.Text("part", part);
      v.Float("offsetX", offsetX); v.Float("offsetY", offsetY); v.Float("offsetZ", offsetZ);
      v.Bool("hideBehind", hideBehind); v.Bool("hideSelf", hideSelf);
      v.Float("fade", fade); v.Float("depthRange", depthRange);
   }

private:
   Output mOuts[kOutCount];
   ImageCable mRender;
   std::string mWarning;
   bool mVisible = false;
   double mLastBeats = -1.0;
};
