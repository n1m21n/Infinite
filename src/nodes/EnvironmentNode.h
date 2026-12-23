#pragma once

#include <string>
#include <vector>

#include "INode.h"

// Loads an equirectangular HDR image (a "chrome ball unwrapped onto a
// rectangle") and hands it to Render 3D as a real, image-based environment -
// in place of, or alongside, Render 3D's own fixed sky/horizon/ground
// gradient.
//
// Two formats, two decoders: Radiance .hdr goes through stb_image's float
// loader (ImageIO does not read it at all), and .exr goes through ImageIO
// itself via Platform::LoadImageFloatRGB, which decodes into an
// extended-range linear colour space rather than clamping to 8-bit sRGB the
// way ImageSourceNode's ordinary image loader does - that clamp is exactly
// why an HDRI needs its own node instead of just plugging an Image Source
// into Render 3D's env pin.
//
// The texture is uploaded once as a mipmapped float sampler. Render 3D reads
// mip 0 straight for the background and for sharp reflections, and reads
// higher mips (roughness-scaled) as a cheap stand-in for both blurred
// reflections and diffuse irradiance. That is a real simplification: it is
// an averaged-mip approximation, not prefiltered split-sum IBL, so specular
// reflections on very glossy metal will look softer than a real-time
// renderer with a proper GGX prefilter. Noted as a follow-up in the README.
class EnvironmentNode : public INode
{
public:
   static INode* Create() { return new EnvironmentNode(); }
   ~EnvironmentNode() override;

   unsigned int GetOutputTexture() override;
   int GetOutputWidth() const override { return mWidth; }
   int GetOutputHeight() const override { return mHeight; }
   void CookIfNeeded(int frameId) override;
   // Only changes when Upload()/EnsurePlaceholder() actually re-upload -
   // lets Render3DNode's scene cache treat a static HDRI as stable rather
   // than assuming it moved every frame. See ImageSourceNode for the same pattern.
   unsigned long long TextureRevision() const override { return mRevision; }

   // Loads `path` (.hdr) into the texture. Returns false and sets
   // LastError() on failure.
   bool Load(const std::string& path);
   bool LoadViaDialog();
   const std::string& LastError() const { return mLastError; }
   const std::string& LoadedPath() const { return mLoadedPath; }

   void ReloadFromPath()
   {
      if (!mLoadedPath.empty())
      {
         const std::string p = mLoadedPath;
         Load(p);
      }
   }

   // The equirectangular texture itself, for Render 3D to sample directly
   // (background and reflections both read this rather than GetOutputTexture,
   // whose only job is the node's own preview thumbnail).
   unsigned int GetEnvironmentTexture();
   // Highest valid mip level of that texture - Render 3D scales this by
   // roughness to pick a blur amount.
   float MaxLod() const { return mMaxLod; }
   bool HasImage() const { return mHasImage; }

   float intensity = 1.0f;
   float rotation = 0.0f; // degrees, about the world Y axis

   // Picture sequence: at 1 or more, the last number in the file's name is replaced by this one (same digit count),
   // so light that moves can be drawn one numbered picture per frame. 0 = the file as named.
   float picture = 0.0f;

   // Row 5.5: source 1 = a physical sky made here instead of a file: Preetham, Shirley and Smits 1999 (the Perez
   // distribution and the turbidity fits for Y, x, y typed from the paper). The sun sits at elevation / azimuth
   // (degrees; azimuth 0 = +X, 90 = +Z) before `rotation`. The sky only: a sun light is its own Light node.
   int source = 0;
   float skyElevation = 45.0f, skyAzimuth = 0.0f, turbidity = 3.0f;

   // Sun extraction: the image's light above `sunThreshold` is taken out of the sky and handed to
   // Render 3D as one sun light, so a bright HDRI sun casts a real shadow. 0 = off, so a scene
   // made before this lights the same; Blender's own default is 10.
   float sunThreshold = 0.0f;
   float sunAngle = 0.526f;      // degrees across the sun disc; a wider sun softens its shadow
   bool sunShadow = true;
   int sunShadowRes = 0;         // 0 = the look's quality, 1 / 2 / 3 = 1024 / 2048 / 4096
   float sunShadowFilter = 1.0f;
   // The extracted sun, before `rotation`: direction toward it, and its light as a linear colour.
   // False when nothing in the image crosses the threshold.
   bool Sun(float dir[3], float light[3]) const;

   // Softboxes painted over the source (EnvironmentBoxes.cpp). source 2 is a black studio, for softboxes alone.
   static constexpr int kMaxBoxes = 6;
   struct Softbox
   {
      float azimuth = 45.0f, elevation = 30.0f; // degrees, as the sky's sun: 0 = +X, 90 = +Z; before `rotation`
      float width = 40.0f, height = 60.0f;      // degrees of sky
      float power = 5.0f, softness = 0.25f, roll = 0.0f;
      float colour[3] = { 1.0f, 1.0f, 1.0f };
      static constexpr int kFieldCount = 8;
      static const char* Key(int box, int field); // "box1Azimuth" ...
      bool operator==(const Softbox& o) const
      {
         return azimuth == o.azimuth && elevation == o.elevation && width == o.width && height == o.height && power == o.power && softness == o.softness &&
                roll == o.roll && colour[0] == o.colour[0] && colour[1] == o.colour[1] && colour[2] == o.colour[2];
      }
   };
   int boxes = 0;
   Softbox box[kMaxBoxes];

   std::string pathInput; // bound to the ImGui text field

   void VisitParams(ParamVisitor& v) override
   {
      v.Text("path", mLoadedPath);
      v.Int("source", source);
      v.Float("skyElevation", skyElevation); v.Float("skyAzimuth", skyAzimuth); v.Float("turbidity", turbidity);
      v.Float("intensity", intensity);
      v.Float("rotation", rotation);
      v.Float("sunThreshold", sunThreshold); v.Float("sunAngle", sunAngle);
      v.Bool("sunShadow", sunShadow); v.Int("sunShadowRes", sunShadowRes);
      v.Float("sunShadowFilter", sunShadowFilter);
      v.Float("picture", picture);
      v.Int("boxes", boxes);
      for (int i = 0; i < kMaxBoxes; i++)
      {
         Softbox& b = box[i];
         float* f[7] = { &b.azimuth, &b.elevation, &b.width, &b.height, &b.power, &b.softness, &b.roll };
         for (int k = 0; k < 7; k++)
            v.Float(Softbox::Key(i, k), *f[k]);
         v.Color(Softbox::Key(i, 7), b.colour);
      }
   }

private:
   // `keep` = hold the decoded picture for the next node that asks; off for sequence pictures, seen once each.
   bool LoadPixels(const std::string& path, bool keep);
   int mPictureShown = 0;
   void EnsurePlaceholder();
   void MakeSky();
   void MakeBlack();
   void PaintBoxes(std::vector<float>& pixels, int& w, int& h);
   bool BoxesChanged() const;
   int mPaintedCount = 0;              // the softboxes in the texture
   Softbox mPainted[kMaxBoxes];
   bool mBlack = false;                // source 2 is what the texture holds
   float mSkyMade[3] = { -1e9f, 0, 0 }; // elevation, azimuth, turbidity of the sky in the texture
   void Upload(const float* pixels, int w, int h);

   unsigned int mTex = 0;
   int mWidth = 0;
   int mHeight = 0;
   float mMaxLod = 0.0f;
   bool mHasImage = false;
   std::string mLoadedPath;
   std::string mLastError;
   unsigned long long mRevision = 0;
   float mUploadedThreshold = -1.0f;   // the threshold the texture was cut at
   bool mHasSun = false;
   float mSunDir[3] = { 0, 1, 0 };
   float mSunLight[3] = { 0, 0, 0 };
};
