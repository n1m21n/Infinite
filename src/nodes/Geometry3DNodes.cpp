#include "Geometry3DNodes.h"
#include "CrumbleNode.h"
#include "CameraFit.h"
#include "ModelParts.h"
#include "engine/Ies.h"
#include "platform/AppPaths.h"
#include "Render3DTonemap.h"
#include "Render3DSheen.h"
#include "Render3DThinFilm.h"
#include "Render3DBsdf.h"
#include "Render3DFresnel.h"
#include "Render3DAb.h"
#include "Render3DHair.h"
#include "Render3DShared.h"
#include "ColorSpace.h"

#include "gl3.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>

#include "Transport.h"
#include "field/MaterialRegistry.h"
#include "MeshWear.h"
#include "BenchReport.h"
#include "SceneNodes.h"
#include "GeometryOpNodes.h"
#include "UtilityNodes.h"
#include "EnvironmentNode.h"

namespace
{
   const std::vector<std::string> kShapeNames = {
      "Plane", "Cube", "Sphere", "Icosphere", "Torus", "Cylinder", "Cone", "Torus Knot",
      "Capsule", "Tube", "Pyramid", "Prism", "Helix", "Supershape",
      "Tetrahedron", "Octahedron", "Dodecahedron", "Rounded Cube", "Mobius Strip",
      // Gear/Star/Arrow carry the "3D" suffix because the 2D shape list already
      // owns those names, and node names are the factory's registry keys - the
      // later registration would silently replace the earlier one.
      "Klein Bottle", "Gear 3D", "Star 3D", "Disc", "Arrow 3D"
   };
   const std::vector<std::string> kShadingNames = { "Lit", "Normals", "UV", "Flat" };
   const std::vector<std::string> kProjectionNames = { "Perspective", "Orthographic", "Equirect 360", "Cubemap 3x2", "Fisheye dome", "Cylindrical 360" };
   const std::vector<std::string> kFisheyeLensNames = { "Equidistant", "Equisolid", "Polynomial" };
   const std::vector<std::string> kRenderPassNames = { "Color", "Depth (Linear)", "Depth (Raw Z)", "Normals", "Position", "Mist",
                                                        "Object Index", "Emission", "Shadow", "AO", "Environment",
                                                        "Albedo", "Object Mask", "Object ID Colors",
                                                        "Diffuse Direct", "Diffuse Indirect", "Diffuse Color",
                                                        "Glossy Direct", "Glossy Indirect", "Glossy Color",
                                                        "Transmission Direct", "Transmission Indirect", "Transmission Color",
                                                        "Subsurface Direct", "Subsurface Indirect", "Subsurface Color", "Vector" };
   const std::vector<std::string> kSampleNames = { "Off", "2x", "4x", "8x" };
   const std::vector<std::string> kMistFalloffNames = { "Quadratic", "Linear", "Inverse Quadratic" };
   const std::vector<std::string> kCavityTypeNames = { "World", "Screen", "Both" };
   const std::vector<std::string> kMotionPositionNames = { "Start on Frame", "Center on Frame", "End on Frame" };
   const std::vector<std::string> kViewShadingNames = { "Rendered", "Solid" };
   const std::vector<std::string> kSolidLightingNames = { "Studio", "MatCap", "Flat" };
   const std::vector<std::string> kSolidColorNames = { "Material", "Attribute", "Single", "Random", "Texture", "Object" };
   const std::vector<std::string> kMatcapNames = { "Clay", "Metal", "Toon", "Gloss" };
   const std::vector<std::string> kTonemapNames = { "None", "ACES", "Reinhard", "AgX", "Neutral", "Brand true" };
   // Row 8.1: Live = the Metal live engine (RT shadows, reflections, GI); Live + settle also path traces once still.
   // Stored as 2 and 3 so old patches keep 0 = Raster, 1 = Path trace. Without Metal only the first two show.
   const std::vector<std::string> kEngineNames = { "Raster", "Path trace", "Live", "Live + settle" };
   const std::vector<std::string> kEngineNamesGl = { "Raster", "Path trace" };
   const std::vector<std::string> kShadowQualityNames = { "1024", "2048", "4096" };
   const std::vector<std::string> kSpriteShapeNames = { "Circle", "Square" };
   const Mesh kEmptyMesh;
   const std::vector<std::string> kSpriteSizeModeNames = { "World", "Screen" };
   const int kShadowSizes[] = { 1024, 2048, 4096 };

   // Reads (never writes) every field a node declares through VisitParams
   // into a flat, comparable vector - used to build Render3DNode's scene
   // cache signature from an arbitrary node (itself, a CameraNode, a
   // LightNode) without hand-listing each one's fields separately.
   struct SnapshotVisitor : ParamVisitor
   {
      std::vector<float> values;
      void Float(const char*, float& v) override { values.push_back(v); }
      void Int(const char*, int& v) override { values.push_back((float)v); }
      void Bool(const char*, bool& v) override { values.push_back(v ? 1.0f : 0.0f); }
      void Text(const char*, std::string&) override {}
      void Color(const char*, float rgb[3]) override
      {
         values.push_back(rgb[0]); values.push_back(rgb[1]); values.push_back(rgb[2]);
      }
   };

   // Depth-only pass from the light's point of view. Shares the instancing
   // attribute layout with the main shader so an instanced source casts shadows
   // from all its copies rather than just the base mesh.
   const char* kShadowVertSrc =
      "#version 150\n"
      "in vec3 aPos;\n"
      "in mat4 aInstance;\n"
      "uniform mat4 uModel;\n"
      "uniform int uInstanced;\n"
      "uniform mat4 uLightViewProj;\n"
      // GPU instances: the same matrix as kVertSrc's mesh branch builds.
      "uniform int uGpuPoints;\n"
      "uniform sampler2D uPointPos;\n"
      "uniform int uPointTexW;\n"
      "uniform mat4 uPointModel;\n"
      "uniform float uPointSizeScale;\n"
      "uniform mat4 uInstanceGroup;\n"
      "uniform mat4 uShapeModel;\n"
      "void main() {\n"
      "   mat4 model = (uInstanced == 1) ? aInstance : uModel;\n"
      "   if (uGpuPoints == 1) {\n"
      "      vec4 point = texelFetch(uPointPos, ivec2(gl_InstanceID % uPointTexW, gl_InstanceID / uPointTexW), 0);\n"
      "      float s = point.w * uPointSizeScale;\n"
      "      vec3 p = (uPointModel * vec4(point.xyz, 1.0)).xyz;\n"
      "      model = uInstanceGroup * mat4(vec4(s, 0.0, 0.0, 0.0), vec4(0.0, s, 0.0, 0.0),\n"
      "                                    vec4(0.0, 0.0, s, 0.0), vec4(p, 1.0)) * uShapeModel;\n"
      "   }\n"
      "   gl_Position = uLightViewProj * model * vec4(aPos, 1.0);\n"
      "}\n";

   const char* kShadowFragSrc =
      "#version 150\n"
      "void main() { }\n";
   const int kSampleCounts[] = { 0, 2, 4, 8 };

   // Not in gl3.h - the anisotropic filter extension predates core profiles and
   // is still exposed only under its EXT names on macOS.
   const GLenum kTextureMaxAnisotropy = 0x84FE;
   const GLenum kMaxTextureMaxAnisotropy = 0x84FF;

   // Give the currently bound texture mipmaps and anisotropic filtering, then
   // put its filter back the way the 2D pipeline left it.
   //
   // Surface textures belong to other nodes: they are ordinary FBO textures
   // built with GL_LINEAR and no mip chain, and a UV-mapped object minifying
   // one of those aliases hard - it is the shimmer you see on a textured cube
   // at 4K. Mipmaps have to be regenerated per frame because the owning node
   // may have re-rendered into the texture since we last looked.
   //
   // The filter is restored afterwards rather than left on: the owner keeps
   // drawing into level 0 without telling us, and leaving a mip filter on a
   // chain that is about to go stale would show up as blur in its own preview.
   // wrap defaults to GL_CLAMP_TO_EDGE, the FBO default every 2D node's
   // texture is created with (GLUtil::EnsureFbo) - a MaterialNode overrides
   // it via its wrapMode param so tiled UVs (a Mapping node's scale > 1, or
   // a mesh authored with UVs outside 0..1) repeat/mirror instead of smearing
   // the edge pixel.
   //
   // The chain is rebuilt only when it can be stale. `tex` is the bound handle; `rev` is the owner's content stamp
   // (IGeometrySource::SurfaceTextureRevision, 0 when it has none). A real stamp that has not moved since the last
   // rebuild means the owner has not drawn into level 0 since. With no stamp, the chain is rebuilt once per Render3D
   // draw pass (gMipPass, bumped by CookOnce): owners cook before the pass pulls them and are memoized per frame, so
   // a texture shared by many objects, or bound as albedo and a map, is no longer rebuilt once per bind.
   unsigned long long gMipPass = 1; // never 0: a fresh stamp (pass 0) must not read as already built
   struct MipStamp { unsigned long long rev = 0, pass = 0; };
   std::unordered_map<unsigned int, MipStamp> gMipStamps;

   void PrepareSurfaceTexture(GLenum wrap = GL_CLAMP_TO_EDGE, unsigned int tex = 0, unsigned long long rev = 0)
   {
      if (tex == 0)
         glGenerateMipmap(GL_TEXTURE_2D);
      else
      {
         MipStamp& st = gMipStamps[tex];
         // GL reuses a deleted texture's handle, and owners' stamps are small counters, so a stamp match alone can
         // name a new texture that has no chain yet; level 1 at half the level-0 width says the chain is there.
         // Within the same draw pass (gMipPass), owners have already cooked and no handles are freed mid-pass, so
         // repeat binds of the same texture skip the two synchronous glGetTexLevelParameteriv queries.
         bool fresh = (st.pass == gMipPass);
         if (!fresh)
         {
            GLint w0 = 0, w1 = 0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w0);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 1, GL_TEXTURE_WIDTH, &w1);
            const bool hasChain = w0 <= 1 || w1 == std::max(1, w0 / 2);
            fresh = hasChain && (rev != 0 && st.rev == rev);
         }
         if (!fresh)
            glGenerateMipmap(GL_TEXTURE_2D);
         if (!fresh || rev != 0)
            st = MipStamp{ fresh ? st.rev : rev, gMipPass };
         if (gMipStamps.size() > 4096)
            gMipStamps.clear(); // handles of deleted textures: forgetting them only costs one rebuild each
      }
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);

      static float sMaxAniso = -1.0f;
      if (sMaxAniso < 0.0f)
      {
         sMaxAniso = 1.0f;
         glGetFloatv(kMaxTextureMaxAnisotropy, &sMaxAniso);
         // Querying an unsupported enum leaves the value untouched and raises
         // GL_INVALID_ENUM; clear it so the next real error is not misread.
         if (glGetError() != GL_NO_ERROR || sMaxAniso < 1.0f)
            sMaxAniso = 1.0f;
      }
      if (sMaxAniso > 1.0f)
         glTexParameterf(GL_TEXTURE_2D, kTextureMaxAnisotropy, std::min(8.0f, sMaxAniso));
   }

   void RestoreSurfaceTexture()
   {
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   }

   // Maps MaterialNode::wrapMode (0=Clamp, 1=Repeat, 2=Mirror) to the GL enum,
   // falling back to Clamp when no Material node is upstream.
   GLenum SurfaceWrapMode(IGeometrySource* source)
   {
      switch (source->MaterialWrap())
      {
      case 1: return GL_REPEAT;
      case 2: return GL_MIRRORED_REPEAT;
      default: return GL_CLAMP_TO_EDGE;
      }
   }

   // Bound in place of a real surface texture when a geometry has none. Binding
   // texture 0 instead leaves the sampler pointing at an incomplete texture,
   // which the macOS driver reports as "unloadable ... using zero texture" -
   // harmless, since uHasTexture gates the sample, but it is a real warning that
   // would mask a real one later.
   unsigned int WhiteTexture()
   {
      static unsigned int sTex = 0;
      if (sTex == 0)
      {
         const unsigned char white[4] = { 255, 255, 255, 255 };
         glGenTextures(1, &sTex);
         glBindTexture(GL_TEXTURE_2D, sTex);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      }
      return sTex;
   }

   // Bound to the environment sampler when no HDRI is patched in, so the
   // sampler is never left pointed at an incomplete texture. uHasEnvMap gates
   // every read of it, so its content is irrelevant.
   unsigned int DummyEnvTexture()
   {
      static unsigned int sTex = 0;
      if (sTex == 0)
      {
         const unsigned char black[4] = { 0, 0, 0, 255 };
         glGenTextures(1, &sTex);
         glBindTexture(GL_TEXTURE_2D, sTex);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      }
      return sTex;
   }

   // Bound to the shadow sampler when shadows are off. A depth sampler pointed
   // at texture 0 is incomplete, and the driver warns about it - the same issue
   // the white texture solves for the colour sampler.
   unsigned int DummyShadowTexture()
   {
      static unsigned int sTex = 0;
      if (sTex == 0)
      {
         const float one = 1.0f; // fully lit
         glGenTextures(1, &sTex);
         glBindTexture(GL_TEXTURE_2D, sTex);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 1, 1, 0,
                      GL_DEPTH_COMPONENT, GL_FLOAT, &one);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
      }
      return sTex;
   }

   // HDRI background pass: a single big triangle covering the screen, drawn
   // just after the clear and before any geometry. Each fragment unprojects
   // its own NDC position back to a world-space ray through the inverse
   // view-projection matrix, rather than carrying the camera's basis vectors
   // through as separate uniforms - one matrix instead of three vectors plus
   // fov math, and it stays correct for both perspective and orthographic
   // projections without a branch.
   const char* kEnvBgVertSrc =
      "#version 150\n"
      "out vec2 vNdc;\n"
      "void main() {\n"
      "   vec2 p = vec2((gl_VertexID == 2) ? 3.0 : -1.0, (gl_VertexID == 1) ? 3.0 : -1.0);\n"
      "   vNdc = p;\n"
      // Just inside the far plane so it survives a depth test against the
      // 1.0 the colour buffer was cleared to.
      "   gl_Position = vec4(p, 0.999999, 1.0);\n"
      "}\n";

   const char* kEnvBgFragSrc =
      "#version 150\n"
      "in vec2 vNdc;\n"
      "out vec4 fragColor;\n"
      "uniform mat4 uInvViewProj;\n"
      "uniform vec3 uCamPos;\n"
      "uniform sampler2D uEnvMap;\n"
      "uniform int uHasEnvMap;\n"
      "uniform float uEnvRotation;\n"
      "uniform vec3 uEnvSky;\n"
      "uniform vec3 uEnvHorizon;\n"
      "uniform vec3 uEnvGround;\n"
      "uniform float uEnvIntensity;\n"
      "uniform float uExposure;\n"
      "uniform int uTonemap;\n"
      "uniform float uBgOpacity;\n"
      "uniform vec4 uFog;\n"
      "uniform vec3 uFogLo;\n"
      "uniform vec3 uFogHi;\n"
      "uniform vec3 uFogColor;\n"
      "uniform vec4 uPlainBg;\n"   // w = 1: the plain clear colour (rgb, sRGB) behind fog instead of the world
      R3D_SRGB_SRC
      R3D_TONEMAP_SRC
      "vec2 dirToEquirect(vec3 d, float rot) {\n"
      "   float phi = atan(d.z, d.x) + rot;\n"
      "   float theta = acos(clamp(d.y, -1.0, 1.0));\n"
      // The loaded HDRI's row 0 is the image's top (sky/zenith) and lands at texture v=0, so
      // "look up" (theta 0) reads v=0. A flipped v here drew every HDRI upside down.
      "   return vec2(phi / 6.28318530718 + 0.5, theta / 3.14159265359);\n"
      "}\n"
      // A plain texture() at the u=0/u=1 wrap uses screen-space ddx/ddy of u
      // to pick a mip - and right at the wrap, adjacent fragments see u flip
      // from ~1 to ~0, so the implicit derivative is huge and the GPU always
      // picks the smallest mip. That paints a seam of the image's average
      // colour up the sky. Fix: derive u twice, once as-is and once shifted
      // half a turn (so ITS wrap lands a quarter-sphere away from this
      // fragment), and feed textureGrad() whichever pair of derivatives is
      // small - one of the two is always seam-free at any given fragment.
      // uEnvMap is only ever bound here when EnvironmentNode::Upload() has
      // run (see hasEnvMap in DrawScene), which always calls
      // glGenerateMipmap, so a non-mipmapped fallback can't be reached.
      "vec3 sampleEquirectSeamSafe(sampler2D tex, vec2 uv) {\n"
      "   vec2 uvA = fract(uv);\n"
      "   vec2 uvB = fract(uv + vec2(0.5, 0.0));\n"
      "   vec2 dxA = dFdx(uvA), dyA = dFdy(uvA);\n"
      "   vec2 dxB = dFdx(uvB), dyB = dFdy(uvB);\n"
      "   vec2 dx = (abs(dxA.x) < abs(dxB.x)) ? dxA : dxB;\n"
      "   vec2 dy = (abs(dyA.x) < abs(dyB.x)) ? dyA : dyB;\n"
      "   return textureGrad(tex, uvA, dx, dy).rgb;\n"
      "}\n"
      "void main() {\n"
      "   vec4 worldH = uInvViewProj * vec4(vNdc, 1.0, 1.0);\n"
      "   vec3 worldPos = worldH.xyz / worldH.w;\n"
      "   vec3 dir = normalize(worldPos - uCamPos);\n"
      "   vec3 col = vec3(0.0);\n"
      "   if (uPlainBg.w > 0.5) {\n"
      "   } else if (uHasEnvMap == 1) {\n"
      "      col = sampleEquirectSeamSafe(uEnvMap, dirToEquirect(dir, uEnvRotation)) * uEnvIntensity;\n"
      "   } else {\n"
      "      float t = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);\n"
      "      vec3 lower = mix(toLinear(uEnvGround), toLinear(uEnvHorizon), smoothstep(0.0, 0.5, t));\n"
      "      col = mix(lower, toLinear(uEnvSky), smoothstep(0.5, 1.0, t)) * uEnvIntensity;\n"
      "   }\n"
      // Fog in front of the sky (row 4.1): its depth along the view through the box, lit by the world's horizon colour.
      "   float fogT = 1.0; vec3 fogS = vec3(0.0);\n"
      "   if (uFog.x > 0.0) {\n"
      "      vec3 inv = 1.0 / mix(dir, vec3(1e-12), lessThan(abs(dir), vec3(1e-12)));\n"
      "      vec3 ta = (uFogLo - uCamPos) * inv, tb = (uFogHi - uCamPos) * inv;\n"
      "      vec3 tn = min(ta, tb), tf = max(ta, tb);\n"
      "      float t0 = max(max(tn.x, tn.y), max(tn.z, 0.0)), t1 = min(min(tf.x, tf.y), tf.z);\n"
      "      if (t1 > t0) {\n"
      "         float od = 0.0, st = (t1 - t0) / 12.0;\n"
      "         vec3 c = 0.5 * (uFogLo + uFogHi), h = max(0.5 * (uFogHi - uFogLo), vec3(1e-4));\n"
      "         for (int k = 0; k < 12; k++) {\n"
      "            vec3 p = uCamPos + dir * (t0 + (float(k) + 0.5) * st);\n"
      "            od += uFog.x * st * (uFog.z > 0.0 ? mix(1.0, max(1.0 - length((p - c) / h), 0.0), uFog.z) : 1.0);\n"
      "         }\n"
      "         fogT = exp(-od);\n"
      "         vec3 fe = uFogHi - uFogLo;\n"
      "         vec3 ms = 1.0 / (1.0 - uFogColor * (1.0 - exp(-uFog.x * mix(1.0, 0.2, uFog.z) * min(fe.x, min(fe.y, fe.z)))));\n"
      "         fogS = (1.0 - fogT) * toLinear(uEnvHorizon) * uEnvIntensity * uFogColor * ms;\n"
      "      }\n"
      "   }\n"
      "   if (uPlainBg.w > 0.5) {\n"
      "      fragColor = vec4(toSrgb(toLinear(uPlainBg.rgb) * fogT + toneMap(fogS * uExposure, uTonemap)), uBgOpacity);\n"
      "      return;\n"
      "   }\n"
      "   col = col * fogT + fogS;\n"
      "   col *= uExposure;\n"
      "   col = toneMap(col, uTonemap);\n"
      "   fragColor = vec4(toSrgb(col), uBgOpacity);\n"
      "}\n";

   const char* kVertSrc =
      "#version 150\n"
      "in vec3 aPos;\n"
      "in vec3 aNormal;\n"
      "in vec2 aUv;\n"
      "in mat4 aInstance;\n"      // per-instance transform, divisor 1
      "in vec3 aInstanceColor;\n" // per-instance tint, divisor 1
      "in vec3 aVertexColor;\n"   // per-vertex tint, from Mesh::vertexColor
      "in vec3 aWear;\n"          // rows 4.4 / 3.3: curvature, cavity, attr per vertex (attrib off = 0)
      "uniform mat4 uModel;\n"
      "uniform int uInstanced;\n"
      "uniform int uInstanceColored;\n"
      "uniform int uHasVertexColor;\n"
      "uniform vec4 uClipPlane[4];\n"
      "uniform int uClipOn;\n"
      "uniform mat4 uViewProj;\n"
      "uniform mat3 uNormalMatrix;\n"
      "uniform mat4 uLightViewProj;\n"
      // Point-cloud sprites: aInstance carries translation + uniform scale
      // only (see the Render3D drawSlot cloud branch), not a full orientation,
      // so the quad is billboarded here against the camera's own right/up
      // axes rather than baking a fixed orientation on the CPU.
      "uniform int uIsSprite;\n"
      "uniform vec3 uCamRight;\n"
      "uniform vec3 uCamUp;\n"
      "uniform vec3 uCamPos;\n"
      "uniform int uSpriteSizeMode;\n" // 0 world, 1 screen (constant pixel size)
      "uniform mat4 uView;\n"
      // GPU points (core/GpuPoints.h): the sprite's position, size and colour
      // come from two textures by instance index instead of from aInstance /
      // aInstanceColor. uPointModel is the source's model x pointMatrix and
      // uPointSizeScale the same factor the CPU path folds into each scale.
      "uniform int uGpuPoints;\n"
      "uniform sampler2D uPointPos;\n"
      "uniform sampler2D uPointColor;\n"
      "uniform int uPointTexW;\n"
      "uniform mat4 uPointModel;\n"
      "uniform float uPointSizeScale;\n"
      // GPU instances (Instance on Points over GPU points, mesh branch): each
      // copy is uInstanceGroup * T(uPointModel * pos) * S(w * uPointSizeScale)
      // * uShapeModel, the matrix InstanceOnPointsNode builds on the CPU.
      "uniform mat4 uInstanceGroup;\n"
      "uniform mat4 uShapeModel;\n"
      "out vec4 vLightSpacePos;\n"
      "out vec3 vWorldPos;\n"
      "out vec3 vLocalPos;\n"
      "out vec3 vNormal;\n"
      "out vec2 vUv;\n"
      "out vec3 vInstanceColor;\n"
      "out vec3 vVertexColor;\n"
      "out vec3 vWear;\n"
      // Motion blur's velocity cook: where this point was last frame, through last
      // frame's camera. uMotionDelta takes this frame's world to last frame's.
      "uniform int uVelocity;\n"
      "uniform mat4 uPrevViewProj;\n"
      "uniform mat4 uMotionDelta;\n"
      "out vec4 vCurClip;\n"
      "out vec4 vPrevClip;\n"
      "void main() {\n"
      "   vec3 worldPos;\n"
      "   vec3 worldNormal;\n"
      "   vec3 instanceColor = aInstanceColor;\n"
      "   if (uIsSprite == 1) {\n"
      "      vec3 instancePos = aInstance[3].xyz;\n"
      "      float instanceScale = aInstance[0][0];\n"
      "      if (uGpuPoints == 1) {\n"
      "         ivec2 texel = ivec2(gl_InstanceID % uPointTexW, gl_InstanceID / uPointTexW);\n"
      "         vec4 point = texelFetch(uPointPos, texel, 0);\n"
      "         instancePos = (uPointModel * vec4(point.xyz, 1.0)).xyz;\n"
      "         instanceScale = point.w * uPointSizeScale;\n"
      "         instanceColor = texelFetch(uPointColor, texel, 0).rgb;\n"
      "      }\n"
      "      float sizeScale = instanceScale;\n"
      "      if (uSpriteSizeMode == 1) {\n"
      "         vec3 viewPos = (uView * vec4(instancePos, 1.0)).xyz;\n"
      "         sizeScale *= max(-viewPos.z, 0.01);\n"
      "      }\n"
      "      worldPos = instancePos + (uCamRight * aPos.x + uCamUp * aPos.y) * sizeScale;\n"
      "      worldNormal = normalize(uCamPos - worldPos);\n"
      "   } else {\n"
      "      mat4 model = (uInstanced == 1) ? aInstance : uModel;\n"
      "      if (uGpuPoints == 1) {\n"
      "         ivec2 texel = ivec2(gl_InstanceID % uPointTexW, gl_InstanceID / uPointTexW);\n"
      "         vec4 point = texelFetch(uPointPos, texel, 0);\n"
      "         float s = point.w * uPointSizeScale;\n"
      "         vec3 p = (uPointModel * vec4(point.xyz, 1.0)).xyz;\n"
      "         model = uInstanceGroup * mat4(vec4(s, 0.0, 0.0, 0.0), vec4(0.0, s, 0.0, 0.0),\n"
      "                                       vec4(0.0, 0.0, s, 0.0), vec4(p, 1.0)) * uShapeModel;\n"
      "         instanceColor = texelFetch(uPointColor, texel, 0).rgb;\n"
      "      }\n"
      "      vec4 world = model * vec4(aPos, 1.0);\n"
      "      worldPos = world.xyz;\n"
      "      worldNormal = (uInstanced == 1)\n"
      "         ? normalize(mat3(model) * aNormal)\n"
      "         : normalize(uNormalMatrix * aNormal);\n"
      "   }\n"
      "   vWorldPos = worldPos;\n"
      "   vLocalPos = aPos;\n"
      "   vNormal = worldNormal;\n"
      "   vUv = aUv;\n"
      "   vWear = aWear;\n"
      // White when there is no per-instance colour, so the fragment shader can
      // multiply unconditionally rather than branching on it.
      "   vInstanceColor = (uInstanceColored == 1) ? instanceColor : vec3(1.0);\n"
      // Sprites carry their colour on aInstanceColor, not aVertexColor - the
      // mesh domain and the point-cloud domain never mix on the same draw.
      "   vVertexColor = (uHasVertexColor == 1 && uIsSprite == 0) ? aVertexColor : vec3(1.0);\n"
      "   vLightSpacePos = uLightViewProj * vec4(worldPos, 1.0);\n"
      "   gl_Position = uViewProj * vec4(worldPos, 1.0);\n"
      // The 3D View's clipping region (Alt+B): four planes, a point is kept on their positive side.
      "   gl_ClipDistance[0] = uClipOn == 1 ? dot(uClipPlane[0], vec4(worldPos, 1.0)) : 1.0;\n"
      "   gl_ClipDistance[1] = uClipOn == 1 ? dot(uClipPlane[1], vec4(worldPos, 1.0)) : 1.0;\n"
      "   gl_ClipDistance[2] = uClipOn == 1 ? dot(uClipPlane[2], vec4(worldPos, 1.0)) : 1.0;\n"
      "   gl_ClipDistance[3] = uClipOn == 1 ? dot(uClipPlane[3], vec4(worldPos, 1.0)) : 1.0;\n"
      "   vCurClip = gl_Position;\n"
      "   vPrevClip = uVelocity == 1 ? uPrevViewProj * (uMotionDelta * vec4(worldPos, 1.0)) : gl_Position;\n"
      "}\n";

   // Linked twice (EnsureShader): once as is, and once with INF_NO_DISCARD
   // defined, for opaque mesh draws with no alpha cutoff. A shader that can
   // discard at all stops a tile GPU (Apple) from removing hidden fragments
   // before shading them, uniform branch or not; the variant draws the same
   // pixels because those draws never take either discard.
   // The fragment shader samples 17 textures. Apple's OpenGL allows 16, and there the program did not link at
   // all, so nothing drew: such a chip goes without the specular map (the newest, and the only one optional here).
   void FitTextureUnits(std::string& frag)
   {
      static const bool sShort = []()
      {
         GLint units = 0;
         glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &units);
         return units > 0 && units < 17;
      }();
      if (sShort)
         frag.insert(frag.find('\n') + 1, "#define INF_NO_SPEC_MAP 1\n");
   }

   const char* kFragSrc =
      "#version 150\n"
      "#ifdef INF_NO_DISCARD\n"
      "#define KILL_FRAGMENT\n"
      "#else\n"
      "#define KILL_FRAGMENT discard\n"
      "#endif\n"
      // Field material programs (row 1.3): EnsureShader splices their library here (MaterialRegistry.h).
      "//@FLD_MAT_LIB@\n"
      "#ifndef FLD_MAT_ANY\n"
      "#define FLD_MAT_ANY 0\n"
      "#endif\n"
      "uniform float uFldProgram;\n" // the draw's program id, 0 = none
      "uniform vec4 uFldPrm[4];\n"   // row 3.4: its live knobs
      "uniform float uFldTime;\n"
      "in vec3 vWorldPos;\n"
      "in vec3 vLocalPos;\n"
      "in vec3 vNormal;\n"
      "in vec2 vUv;\n"
      "in vec3 vInstanceColor;\n"
      "in vec3 vVertexColor;\n"
      "in vec3 vWear;\n"
      "in vec4 vLightSpacePos;\n"
      "in vec4 vCurClip;\n"
      "in vec4 vPrevClip;\n"
      "#ifdef INF_MRT_PASSES\n"
      "out vec4 fragDepthOut;\n"
      "out vec4 fragNormalOut;\n"
      "out vec4 fragAlbedoOut;\n"
      "out vec4 fragMaskOut;\n"
      "out vec4 fragIdOut;\n"
      "#define fragColor fragDepthOut\n"
      "#else\n"
      "out vec4 fragColor;\n"
      "#endif\n"
      "uniform int uVelocity;\n"
      "uniform vec2 uVelocityScale;\n"   // NDC to encoded: half the size over twice the longest smear
      "uniform mat4 uViewProj;\n"
      "uniform vec3 uBaseColor;\n"
      "uniform float uMetallic;\n"
      "uniform float uRoughness;\n"
      "uniform float uOpacity;\n"
      "uniform int uShading;\n"
      "uniform int uTwoSided;\n"
      "uniform int uRenderPass;\n"
      "uniform float uMistStart;\n"
      "uniform float uMistDepth;\n"
      "uniform float uMistFalloff;\n"   // the power: 2 quadratic, 1 linear, 0.5 inverse quadratic
      "uniform float uMistIntensity;\n"
      "uniform float uMistHeight;\n"
      "uniform int uObjectIndex;\n"
      "uniform int uPassMask;\n"
      "uniform int uDrawSlot;\n"
      "uniform int uSolid;\n"
      "uniform int uSolidLighting;\n"
      "uniform int uSolidColor;\n"
      "uniform vec3 uSolidSingle;\n"
      "uniform int uMatcap;\n"
      "uniform int uSolidSpecular;\n"
      "uniform int uStudioWorld;\n"
      "uniform float uStudioRotation;\n"
      "uniform vec4 uSolidOpt;\n"       // studio intensity, matcap flip, shadow intensity, 0
      "uniform float uDrawRandom;\n"
      "uniform vec3 uObjectColor;\n"
      "uniform mat4 uView;\n"
      "uniform float uPassThreshold;\n"
      "uniform float uNear;\n"
      "uniform float uFar;\n"
      "uniform float uIor;\n"
      "uniform float uSpecular;\n"
      "uniform float uClearcoat;\n"
      "uniform float uClearcoatRoughness;\n"
      "uniform float uSubsurface;\n"
      "uniform vec3 uSubsurfaceColor;\n"
      "uniform float uSubsurfaceRadius;\n"
      "uniform vec3 uSssRadius;\n"
      "uniform float uTranslucency;\n"
      "uniform float uSssK;\n"
      "uniform float uSheen;\n"
      "uniform vec3 uSheenColor;\n"
      "uniform float uSheenRoughness;\n"
      "uniform float uSheenDir;\n"   // row 5.1
      "uniform float uIridescence;\n"
      "uniform float uIridescenceIor;\n"
      "uniform float uIridescenceThickness;\n"
      "uniform float uAnisotropy;\n"
      "uniform float uAnisotropyRotation;\n"
      "uniform float uDispersion;\n"
      "uniform float uAlphaCutoff;\n"
      "uniform int uTextureAlpha;\n"
      "uniform float uTransmission;\n"
      "uniform float uTransmissionRoughness;\n"
      "uniform sampler2D uSceneColor;\n"
      "uniform float uSceneMaxLod;\n"
      "uniform vec2 uScreenSize;\n"
      "uniform vec3 uLightDir[64];\n"
      "uniform vec3 uLightAim[64];\n"
      "uniform int uWire;\n"
      "uniform vec3 uLightColor[64];\n"
      "uniform float uLightIntensity[64];\n"
      "uniform int uLightType[64];\n"
      "uniform float uLightSpotAngle[64];\n"
      "uniform float uLightSpotPenumbra[64];\n"
      "uniform vec2 uLightArea[64];\n"
      "uniform vec4 uLightTerms[64];\n"   // diffuse, specular, transmission, falloff (< 0: hard)
      "uniform float uLightCutoff[64];\n"  // no light past this distance; 0 = none
      // Row 4.2: point / spot keep an IES row + 1 in uLightArea.y (0 = none): four profiles x 32 vertical samples
      // (0..180 degrees off the aim), azimuth-averaged, four to a vec4.
      "uniform vec4 uIesTab[32];\n"
      "float lightFalloff(float dist, float k) {\n"
      "   if (k >= 0.0) return 1.0 / (1.0 + dist * dist * k);\n"
      "   return min(1.0 / max(dist * dist * -k, 1e-4), 20.0);\n"
      "}\n"
      R3D_AREA_SRC
      "uniform int uLightCount;\n"
      "uniform int uLightMask;\n"
      "uniform vec3 uAmbient;\n"
      "uniform sampler3D uProbeTex;\n"
      "uniform sampler3D uProbeDepth;\n"
      "uniform int uHasProbes;\n"
      "uniform vec3 uProbeLo;\n"
      "uniform vec3 uProbeStep;\n"
      "uniform ivec3 uProbeDims;\n"
      "uniform float uRim;\n"
      "uniform vec3 uCamPos;\n"
      "uniform sampler2D uTexture;\n"
      "uniform int uHasTexture;\n"
      "uniform sampler2D uRoughnessMap;\n"
      "uniform sampler2D uMetallicMap;\n"
      "uniform sampler2D uNormalMap;\n"
      "uniform sampler2D uAoMap;\n"
      "uniform sampler2D uEmissionMap;\n"
      "uniform sampler2D uClearcoatMap;\n"
      "uniform sampler2D uSheenMap;\n"
      "uniform sampler2D uOpacityMap;\n"
      "uniform sampler2D uTransmissionMap;\n"
      "#ifndef INF_NO_SPEC_MAP\n"
      "uniform sampler2D uSpecularMap;\n"
      "#endif\n"
      "uniform int uHasRoughnessMap;\n"
      "uniform int uHasMetallicMap;\n"
      "uniform int uHasNormalMap;\n"
      "uniform int uRibbonPrim;\n"
      "uniform int uHair;\n"            // Hair model: the Chiang fibre BSDF along vNormal (Render3DHair.h)
      "uniform vec3 uHairSigma;\n"
      "uniform float uHairRadial;\n"
      "uniform float uHairShift;\n"
      "uniform int uFurMesh;\n"
      "uniform int uHasAoMap;\n"
      "uniform int uHasEmissionMap;\n"
      "uniform int uHasClearcoatMap;\n"
      "uniform int uHasSheenMap;\n"
      "uniform int uHasOpacityMap;\n"
      "uniform int uHasTransmissionMap;\n"
      "uniform int uHasSpecularMap;\n"
      // Row 2.4 field images: all 16 texture units are taken, so img(slot, uv) borrows the four map units a material
      // wires least; the draw binds the picture there and switches that map off.
      "#if FLD_MAT_ANY\n"
      "vec4 fldImg(int slot, vec2 uv)\n"
      "{\n"
      "   if (slot == 0) return texture(uClearcoatMap, uv);\n"
      "   if (slot == 1) return texture(uSheenMap, uv);\n"
      "   if (slot == 2) return texture(uTransmissionMap, uv);\n"
      "   return texture(uAoMap, uv);\n"
      "}\n"
      "#endif\n"
      "uniform float uNormalStrength;\n"
      "uniform int uNormalBump;\n"
      // Mapping: which coordinate space the material maps sample (UV /
      // Generated / Object) and the offset/rotation/scale applied to it before
      // lookup. uObjLo/uObjHi are the mesh's own object-space bounds, needed to
      // normalise Generated coordinates into the mesh's own box.
      "uniform int uMapSpace;\n"
      "uniform vec3 uMapTranslate;\n"
      "uniform vec3 uMapRotate;\n"
      "uniform vec3 uMapScale;\n"
      "uniform float uTriplanarBlend;\n"
      "uniform float uBreakup;\n"
      "uniform float uDetailScale;\n"
      "uniform float uDetailStrength;\n"
      "uniform vec3 uObjLo;\n"
      "uniform vec3 uObjHi;\n"
      "uniform float uExposure;\n"
      "uniform int uTonemap;\n"
      "uniform vec3 uEmissionColor;\n"
      "uniform float uEmission;\n"
      "uniform vec3 uEnvSky;\n"
      "uniform vec3 uEnvHorizon;\n"
      "uniform vec3 uEnvGround;\n"
      "uniform float uEnvIntensity;\n"
      "uniform sampler2D uEnvMap;\n"
      "uniform int uHasEnvMap;\n"
      "uniform float uEnvRotation;\n"
      "uniform float uEnvMaxLod;\n"
      "uniform sampler2DShadow uShadowMap;\n"
      "uniform mat4 uLightViewProj;\n"
      // Fog (row 4.1): x peak extinction per unit (0 off), y HG g, z falloff (0 even box .. 1 soft puff); the box and
      // the scattered share (linear).
      "uniform vec4 uFog;\n"
      "uniform vec3 uFogLo;\n"
      "uniform vec3 uFogHi;\n"
      "uniform vec3 uFogColor;\n"
      "uniform int uShadowsOn;\n"
      "uniform int uShadowLight;\n"
      "uniform float uShadowBias;\n"
      "uniform float uShadowSoftness;\n"
      "uniform float uShadowStrength;\n"
      "uniform float uShadowTexel;\n"
      "uniform sampler2D uShadowDepth;\n"   // the same map read as plain depth, for the blocker search
      "uniform float uPenumbraScale;\n"     // area light: penumbra radius in texels per unit of map depth; 0 = fixed kernel

      "uniform int uIsSprite;\n"
      "uniform int uSpriteShape;\n" // 0 circle, 1 square
      "\n"
      "float fogShapeGL(vec3 p) {\n"
      "   if (uFog.z <= 0.0) return 1.0;\n"
      "   vec3 c = 0.5 * (uFogLo + uFogHi), h = max(0.5 * (uFogHi - uFogLo), vec3(1e-4));\n"
      "   return mix(1.0, max(1.0 - length((p - c) / h), 0.0), uFog.z);\n"
      "}\n"
      // Optical depth from p toward the light (direction ld, up to tmax) through the fog box, 6 midpoints.
      "float fogLightOD(vec3 p, vec3 ld, float tmax) {\n"
      "   vec3 li = 1.0 / mix(ld, vec3(1e-12), lessThan(abs(ld), vec3(1e-12)));\n"
      "   vec3 la = (uFogLo - p) * li, lb = (uFogHi - p) * li;\n"
      "   vec3 n0 = min(la, lb), f0 = max(la, lb);\n"
      "   float a = max(max(n0.x, n0.y), max(n0.z, 0.0)), b = min(min(f0.x, f0.y), min(f0.z, tmax));\n"
      "   if (b <= a) return 0.0;\n"
      "   if (uFog.z <= 0.0) return uFog.x * (b - a);\n"
      "   float ls = (b - a) / 6.0, acc = 0.0;\n"
      "   for (int j = 0; j < 6; j++) acc += fogShapeGL(p + ld * (a + (float(j) + 0.5) * ls));\n"
      "   return uFog.x * acc * ls;\n"
      "}\n"
      "vec2 gShadowDzDuv = vec2(0.0);\n"   // set at the top of main(), where derivatives are defined
      "float shadowFactor(vec3 normal, vec3 lightDir) {\n"
      "   if (uShadowsOn == 0) return 1.0;\n"
      "   vec3 proj = vLightSpacePos.xyz / max(vLightSpacePos.w, 1e-6);\n"
      "   proj = proj * 0.5 + 0.5;\n"
      "   if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0)\n"
      "      return 1.0;\n"
      // How far depth moves across one texel grows with the tangent of the light's angle to the surface.
      "   float cosL = clamp(dot(normal, lightDir), 0.05, 1.0);\n"
      "   float bias = uShadowBias * (1.0 + min(sqrt(1.0 - cosL * cosL) / cosL, 10.0));\n"
      "   float lit = 0.0;\n"
      "   if (uShadowSoftness <= 2.0) {\n"
      "      for (int x = -1; x <= 1; x++) {\n"
      "         for (int y = -1; y <= 1; y++) {\n"
      "            vec2 offset = vec2(float(x), float(y)) * uShadowTexel * uShadowSoftness;\n"
      "            lit += texture(uShadowMap, vec3(proj.xy + offset, proj.z - bias));\n"
      "         }\n"
      "      }\n"
      "      return mix(1.0, lit / 9.0, uShadowStrength);\n"
      "   }\n"
      // A wide kernel (an area light) takes a rotated 16-tap spiral instead of a stretched 3x3, which
      // would show nine copies of the edge. Each tap's depth follows the receiver's plane, so a
      // kernel tens of texels wide does not shadow the surface it lies on.
      "   float spin = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
      "   float kernel = uShadowSoftness;\n"
      // An area light (PCSS): find the average depth of what blocks this point, then widen the
      // kernel by how far the receiver sits behind it, so contact stays sharp and the tail goes soft.
      "   if (uPenumbraScale > 0.0) {\n"
      "      float sum = 0.0, count = 0.0;\n"
      "      for (int k = 0; k < 16; k++) {\n"
      "         float r = sqrt((float(k) + 0.5) / 16.0);\n"
      "         float a = float(k) * 2.3999632 + spin + 1.3;\n"
      "         vec2 offset = vec2(cos(a), sin(a)) * r * uShadowTexel * uShadowSoftness;\n"
      "         float ref = proj.z - bias + clamp(dot(gShadowDzDuv, offset), -0.02, 0.02);\n"
      "         float d = texture(uShadowDepth, proj.xy + offset).r;\n"
      "         if (d < ref) { sum += d; count += 1.0; }\n"
      "      }\n"
      "      if (count == 0.0) return 1.0;\n"
      "      kernel = clamp((proj.z - sum / count) * uPenumbraScale, 1.0, uShadowSoftness);\n"
      "   }\n"
      "   for (int k = 0; k < 16; k++) {\n"
      "      float r = sqrt((float(k) + 0.5) / 16.0);\n"
      "      float a = float(k) * 2.3999632 + spin;\n"
      "      vec2 offset = vec2(cos(a), sin(a)) * r * uShadowTexel * kernel;\n"
      "      float dz = clamp(dot(gShadowDzDuv, offset), -0.02, 0.02);\n"
      "      lit += texture(uShadowMap, vec3(proj.xy + offset, proj.z - bias + dz));\n"
      "   }\n"
      "   return mix(1.0, lit / 16.0, uShadowStrength);\n"
      "}\n"
      "\n"
      R3D_SRGB_SRC
      "\n"
      R3D_TONEMAP_SRC
      "\n"
      "vec3 toneDisplay(vec3 c) {\n"
      "   return toneMap(c, uTonemap);\n"
      "}\n"
      "\n"
      "float ditherOffset() {\n"
      "   vec2 p = floor(gl_FragCoord.xy);\n"
      "   float v = fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);\n"
      "   return (v - 0.5) / 255.0;\n"
      "}\n"
      "\n"
      "vec2 dirToEquirect(vec3 d) {\n"
      "   float phi = atan(d.z, d.x) + uEnvRotation;\n"
      "   float theta = acos(clamp(d.y, -1.0, 1.0));\n"
      "   return vec2(phi / 6.28318530718 + 0.5, theta / 3.14159265359);\n"
      "}\n"
      "\n"
      "vec3 sampleEnv(vec3 dir, float rough) {\n"
      "   if (uHasEnvMap == 1) {\n"
      "      float lod = clamp(rough, 0.0, 1.0) * uEnvMaxLod;\n"
      "      return textureLod(uEnvMap, dirToEquirect(dir), lod).rgb * uEnvIntensity;\n"
      "   }\n"
      "   float t = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);\n"
      "   vec3 lower = mix(toLinear(uEnvGround), toLinear(uEnvHorizon), smoothstep(0.0, 0.5, t));\n"
      "   vec3 env = mix(lower, toLinear(uEnvSky), smoothstep(0.5, 1.0, t));\n"
      "   return mix(env, toLinear(uEnvHorizon), rough * rough) * uEnvIntensity;\n"
      "}\n"
      "\n"
      // Diffuse light from the probe grid. Each probe holds six axis faces (slabs along z) mixed by n
      // squared, and per face the mean distance to what it saw and its square. The eight probes around
      // a point weigh by trilinear share, by facing the point's side, and by whether they could see it
      // (a Chebyshev test on that distance), so light behind a wall stays out. Past the grid's edge
      // it fades to the world over one cell.
      "vec4 probeFace(ivec3 c, int f) {\n"
      "   return texelFetch(uProbeTex, ivec3(c.xy, f * uProbeDims.z + c.z), 0);\n"
      "}\n"
      "vec2 probeDepth(ivec3 c, int f) {\n"
      "   return texelFetch(uProbeDepth, ivec3(c.xy, f * uProbeDims.z + c.z), 0).xy;\n"
      "}\n"
      "vec3 probeIrr(vec3 p, vec3 n, vec3 r, out vec3 irrR) {\n"
      "   vec3 envIrr = sampleEnv(n, 1.0);\n"
      "   irrR = sampleEnv(r, 1.0);\n"
      "   if (uHasProbes == 0) return envIrr;\n"
      "   vec3 envR = irrR;\n"
      "   float minStep = min(uProbeStep.x, min(uProbeStep.y, uProbeStep.z));\n"
      "   vec3 q = p + n * 0.25 * minStep;\n"
      "   vec3 g = (q - uProbeLo) / uProbeStep;\n"
      "   vec3 dmax = vec3(uProbeDims - 1);\n"
      "   float fade = clamp(1.0 - length(max(-g, vec3(0.0)) + max(g - dmax, vec3(0.0))), 0.0, 1.0);\n"
      "   if (fade <= 0.0) return envIrr;\n"
      "   vec3 r2 = r * r;\n"
      "   ivec3 fr3 = ivec3(r.x >= 0.0 ? 0 : 1, r.y >= 0.0 ? 2 : 3, r.z >= 0.0 ? 4 : 5);\n"
      "   vec3 sumR = vec3(0.0);\n"
      "   g = clamp(g, vec3(0.0), dmax);\n"
      "   ivec3 b = min(ivec3(floor(g)), uProbeDims - 2);\n"
      "   vec3 fr = g - vec3(b);\n"
      "   vec3 n2 = n * n;\n"
      "   ivec3 fn = ivec3(n.x >= 0.0 ? 0 : 1, n.y >= 0.0 ? 2 : 3, n.z >= 0.0 ? 4 : 5);\n"
      "   vec3 sum = vec3(0.0);\n"
      "   float wsum = 0.0;\n"
      "   for (int i = 0; i < 8; i++) {\n"
      "      ivec3 o = ivec3(i & 1, (i >> 1) & 1, (i >> 2) & 1);\n"
      "      ivec3 c = b + o;\n"
      "      vec3 tri = mix(1.0 - fr, fr, vec3(o));\n"
      "      float w = tri.x * tri.y * tri.z;\n"
      "      vec3 pp = uProbeLo + vec3(c) * uProbeStep;\n"
      "      vec3 d = q - pp;\n"
      "      float dist = max(length(d), 1e-4);\n"
      "      vec3 dir = d / dist;\n"
      "      float face = (dot(-dir, n) + 1.0) * 0.5;\n"
      "      w *= face * face + 0.05;\n"
      "      vec3 dd = dir * dir;\n"
      "      ivec3 fd = ivec3(dir.x >= 0.0 ? 0 : 1, dir.y >= 0.0 ? 2 : 3, dir.z >= 0.0 ? 4 : 5);\n"
      "      vec2 m = probeDepth(c, fd.x) * dd.x + probeDepth(c, fd.y) * dd.y + probeDepth(c, fd.z) * dd.z;\n"
      "      if (dist > m.x) {\n"
      "         float var = max(m.y - m.x * m.x, 0.01 * minStep * minStep);\n"
      "         float dx = dist - m.x;\n"
      "         float ch = var / (var + dx * dx);\n"
      "         w *= ch * ch * ch;\n"
      "      }\n"
      "      vec4 fx = probeFace(c, fn.x), fy = probeFace(c, fn.y), fz = probeFace(c, fn.z);\n"
      "      w *= fx.a;\n"
      "      sum += (fx.rgb * n2.x + fy.rgb * n2.y + fz.rgb * n2.z) * w;\n"
      "      wsum += w;\n"
      "      sumR += (probeFace(c, fr3.x).rgb * r2.x + probeFace(c, fr3.y).rgb * r2.y + probeFace(c, fr3.z).rgb * r2.z) * w;\n"
      "   }\n"
      "   if (wsum < 1e-5) return envIrr;\n"
      "   irrR = mix(envR, sumR / wsum, fade);\n"
      "   return mix(envIrr, sum / wsum, fade);\n"
      "}\n"
      "\n"
      "float distributionGGX(float nDotH, float rough) {\n"
      "   float a = rough * rough;\n"
      "   float a2 = a * a;\n"
      "   float d = nDotH * nDotH * (a2 - 1.0) + 1.0;\n"
      "   return a2 / max(3.14159265 * d * d, 1e-7);\n"
      "}\n"
      "float distributionAnisotropic(vec3 h, vec3 n, vec3 t, vec3 b, float rough, float aniso) {\n"
      "   float a = rough * rough;\n"
      "   float ax = max(a * (1.0 + aniso), 0.001);\n"
      "   float ay = max(a * (1.0 - aniso), 0.001);\n"
      "   float xDotH = dot(t, h);\n"
      "   float yDotH = dot(b, h);\n"
      "   float nDotH = dot(n, h);\n"
      "   float d = (xDotH * xDotH) / (ax * ax) + (yDotH * yDotH) / (ay * ay) + nDotH * nDotH;\n"
      "   return 1.0 / max(3.14159265 * ax * ay * d * d, 1e-7);\n"
      "}\n"
      R3D_SHEEN_GLSL
      "#define HAIR_ATAN2(y, x) atan(y, x)\n"
      "#define HAIR_OUT out float\n"
      R3D_HAIR_SRC
      R3D_THINFILM_SRC
      "float geometrySchlickGGX(float nDotV, float rough) {\n"
      "   float r = rough + 1.0;\n"
      "   float k = (r * r) / 8.0;\n"
      "   return nDotV / (nDotV * (1.0 - k) + k);\n"
      "}\n"
      R3D_BSDF_SRC
      R3D_FRESNEL_SRC
      "#ifdef R3D_AB_GGX\n"
      "#define R3D_G2(nv, nl, r) ggxG2(nv, nl, r)\n"
      "#else\n"
      "#define R3D_G2(nv, nl, r) (geometrySchlickGGX(nv, r) * geometrySchlickGGX(nl, r))\n"
      "#endif\n"
      "vec3 fresnelSchlick(float cosTheta, vec3 f0) {\n"
      "   return fresnelExact(cosTheta, f0);\n"
      "}\n"
      "bool gPom = false;\n"
      "vec2 gPomDx = vec2(0.0), gPomDy = vec2(0.0);\n"
      "void getCotangentFrame(vec3 normal, vec3 pos, vec2 uv, out vec3 tangent, out vec3 bitangent) {\n"
      "   vec3 dp1 = dFdx(pos);\n"
      "   vec3 dp2 = dFdy(pos);\n"
      "   vec2 duv1 = gPom ? gPomDx : dFdx(uv);\n"
      "   vec2 duv2 = gPom ? gPomDy : dFdy(uv);\n"
      "   vec3 dp2perp = cross(dp2, normal);\n"
      "   vec3 dp1perp = cross(normal, dp1);\n"
      "   vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;\n"
      "   vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;\n"
      "   float maxLen = max(dot(t, t), dot(b, b));\n"
      "   if (maxLen > 1e-12) {\n"
      "      tangent = normalize(t);\n"
      "      bitangent = normalize(b);\n"
      "   } else {\n"
      "      tangent = abs(normal.z) < 0.999 ? normalize(cross(normal, vec3(0.0, 0.0, 1.0))) : normalize(cross(normal, vec3(1.0, 0.0, 0.0)));\n"
      "      bitangent = normalize(cross(normal, tangent));\n"
      "   }\n"
      "}\n"
      // A repeating read at an explicit LOD from the unwrapped uv's derivatives, so fract() leaves no mip seam.
      "vec4 tapRepeat(sampler2D tex, vec2 uv, vec2 dx, vec2 dy) {\n"
      "   vec2 size = vec2(textureSize(tex, 0));\n"
      "   float rho = max(length(dx * size), length(dy * size));\n"
      "   return textureLod(tex, fract(uv), max(log2(max(rho, 1e-6)), 0.0));\n"
      "}\n"
      "float brkHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
      "float brkNoise(vec2 p) {\n"
      "   vec2 i = floor(p); vec2 f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
      "   return mix(mix(brkHash(i), brkHash(i + vec2(1.0, 0.0)), f.x), mix(brkHash(i + vec2(0.0, 1.0)), brkHash(i + vec2(1.0, 1.0)), f.x), f.y);\n"
      "}\n"
      // Breakup (repetition hiding after Quilez): a slow noise picks one of 8 tile offsets per area and blends neighbours.
      // Row 4.2: under parallax the shifted uv steps between pixels, so reads take the unshifted uv's LOD.
      "vec4 tapMap(sampler2D tex, vec2 uv) {\n"
      "   if (gPom) { vec2 size = vec2(textureSize(tex, 0)); return textureLod(tex, uv, max(log2(max(max(length(gPomDx * size), length(gPomDy * size)), 1e-6)), 0.0)); }\n"
      "   if (uBreakup <= 0.001) return texture(tex, uv);\n"
      "   vec2 dx = dFdx(uv), dy = dFdy(uv);\n"
      "   float k = brkNoise(uv * 0.6) * 8.0;\n"
      "   float i = floor(k), fk = k - i;\n"
      "   vec4 ca = tapRepeat(tex, uv + sin(vec2(3.0, 7.0) * i), dx, dy);\n"
      "   vec4 cb = tapRepeat(tex, uv + sin(vec2(3.0, 7.0) * (i + 1.0)), dx, dy);\n"
      "   vec4 u = mix(ca, cb, smoothstep(0.2, 0.8, fk - 0.1 * dot(ca.rgb - cb.rgb, vec3(1.0))));\n"
      "   return uBreakup >= 0.999 ? u : mix(tapRepeat(tex, uv, dx, dy), u, uBreakup);\n"
      "}\n"
      "vec3 tangentSample(vec2 uv, float strength, bool tile) {\n"
      "   vec3 sampled;\n"
      "   vec2 dx = dFdx(uv), dy = dFdy(uv);\n"
      "   if (gPom) { dx = gPomDx * (tile ? uDetailScale : 1.0); dy = gPomDy * (tile ? uDetailScale : 1.0); }\n"
      "   if (uNormalBump == 1) {\n"
      // The four taps sit one texel apart at the mip the sampler reads (0 without mips), so a far bump keeps its
      // true mean slope instead of flattening.
      "      vec2 tsz = vec2(textureSize(uNormalMap, 0));\n"
      "      float mipS = sqrt(max(max(dot(dx * tsz, dx * tsz), dot(dy * tsz, dy * tsz)), 1.0));\n"
      "      vec2 px = mipS / vec2(textureSize(uNormalMap, 0));\n"
      "      const vec3 lum = vec3(0.2126, 0.7152, 0.0722);\n"
      "      float hl = dot((tile ? tapRepeat(uNormalMap, uv - vec2(px.x, 0.0), dx, dy) : tapMap(uNormalMap, uv - vec2(px.x, 0.0))).rgb, lum);\n"
      "      float hr = dot((tile ? tapRepeat(uNormalMap, uv + vec2(px.x, 0.0), dx, dy) : tapMap(uNormalMap, uv + vec2(px.x, 0.0))).rgb, lum);\n"
      "      float hd = dot((tile ? tapRepeat(uNormalMap, uv - vec2(0.0, px.y), dx, dy) : tapMap(uNormalMap, uv - vec2(0.0, px.y))).rgb, lum);\n"
      "      float hu = dot((tile ? tapRepeat(uNormalMap, uv + vec2(0.0, px.y), dx, dy) : tapMap(uNormalMap, uv + vec2(0.0, px.y))).rgb, lum);\n"
      "      sampled = normalize(vec3((hl - hr) * 2.0 / mipS, (hd - hu) * 2.0 / mipS, 1.0));\n"
      "   } else {\n"
      "      sampled = (tile ? tapRepeat(uNormalMap, uv, dx, dy) : tapMap(uNormalMap, uv)).rgb * 2.0 - 1.0;\n"
      "   }\n"
      "   sampled.xy *= strength;\n"
      "   sampled.z = max(sampled.z, 1e-3);\n"
      "   return sampled;\n"
      "}\n"
      "vec3 applyNormalMap(vec3 normal, vec2 uv) {\n"
      "   vec3 tangent, bitangent;\n"
      "   getCotangentFrame(normal, vWorldPos, uv, tangent, bitangent);\n"
      "   mat3 tbn = mat3(tangent, bitangent, normal);\n"
      "   vec3 sampled = tangentSample(uv, uNormalStrength, false);\n"
      // Detail: the same map again at uv * detail scale, always tiling, whiteout-blended on top.
      "   if (uDetailScale > 0.0) {\n"
      "      vec3 d = tangentSample(uv * uDetailScale, uDetailStrength, true);\n"
      "      sampled = normalize(vec3(sampled.xy + d.xy, sampled.z * d.z));\n"
      "   }\n"
      "   return normalize(tbn * sampled);\n"
      "}\n"
      // Row 4.2: parallax occlusion on a bump (grey height) map, as the Metal raster: height 1 is the surface, a full
      // step is 4 x strength texels deep (the relief the bump normal reads); secant refine; 8-step self-shadow.
      "float gPomH = 1.0, gPomScale = 0.0;\n"
      "vec3 gPomT = vec3(0.0), gPomB = vec3(0.0), gPomN = vec3(0.0, 0.0, 1.0);\n"
      "float pomH(vec2 uv) { return dot(tapMap(uNormalMap, uv).rgb, vec3(0.2126, 0.7152, 0.0722)); }\n"
      "vec2 pomMarch(vec2 uv, vec3 vTS, float scale) {\n"
      "   float ns = mix(32.0, 8.0, abs(vTS.z)), dl = 1.0 / ns;\n"
      "   vec2 dUv = -vTS.xy / max(vTS.z, 0.1) * scale / ns;\n"
      "   float layer = 1.0, hc = pomH(uv), hp = hc;\n"
      "   vec2 c = uv, cp = uv;\n"
      "   for (int i = 0; i < 32 && hc < layer; i++) { cp = c; hp = hc; c += dUv; layer -= dl; hc = pomH(c); }\n"
      "   float a = hc - layer, b = hp - (layer + dl);\n"
      "   float w = a - b > 1e-6 ? a / (a - b) : 0.0;\n"
      "   gPomH = layer + w * dl;\n"
      "   return mix(c, cp, w);\n"
      "}\n"
      "float pomShadow(vec2 c, vec3 lTS) {\n"
      "   if (gPomScale <= 0.0 || lTS.z <= 0.0 || gPomH >= 0.999) return 1.0;\n"
      "   vec2 dUv = lTS.xy / max(lTS.z, 0.1) * gPomScale * (1.0 - gPomH) / 8.0;\n"
      "   float m = 0.0;\n"
      "   for (int i = 1; i <= 8; i++) m = max(m, pomH(c + dUv * float(i)) - (gPomH + (1.0 - gPomH) * float(i) / 8.0));\n"
      "   return 1.0 - smoothstep(0.0, 0.05, m);\n"
      "}\n"
      "\n"
      "vec3 fresnelSchlickRoughness(float cosTheta, vec3 f0, float rough) {\n"
      "   vec3 ceiling = max(vec3(1.0 - rough), f0);\n"
      "   return f0 + (ceiling - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);\n"
      "}\n"
      "\n"
      "vec3 mapRotate(vec3 p, vec3 r) {\n"
      "   float cx = cos(r.x), sx = sin(r.x);\n"
      "   float cy = cos(r.y), sy = sin(r.y);\n"
      "   float cz = cos(r.z), sz = sin(r.z);\n"
      "   p = vec3(p.x, cx * p.y - sx * p.z, sx * p.y + cx * p.z);\n"
      "   p = vec3(cy * p.x + sy * p.z, p.y, -sy * p.x + cy * p.z);\n"
      "   p = vec3(cz * p.x - sz * p.y, sz * p.x + cz * p.y, p.z);\n"
      "   return p;\n"
      "}\n"
      "\n"
      "vec2 computeMapUv(vec3 n) {\n"
      "   vec3 base;\n"
      "   if (uMapSpace == 1) {\n"
      "      vec3 size = max(uObjHi - uObjLo, vec3(1e-5));\n"
      "      base = (vLocalPos - uObjLo) / size;\n"
      "   } else if (uMapSpace == 2) {\n"
      "      base = vLocalPos;\n"
      "   } else {\n"
      "      base = vec3(vUv, 0.0);\n"
      "   }\n"
      "   base = mapRotate(base * uMapScale, uMapRotate) + uMapTranslate;\n"
      "   if (uMapSpace == 0) return base.xy;\n"
      "   vec3 an = abs(n);\n"
      "   if (an.x >= an.y && an.x >= an.z) return base.yz;\n"
      "   if (an.y >= an.x && an.y >= an.z) return base.xz;\n"
      "   return base.xy;\n"
      "}\n"
      "\n"
      // Sprite quads discard their round corners before the texture is read.
      // Implicit-derivative sampling after a divergent discard is undefined, and
      // on macOS it made the mip level (so a few pixels) differ from run to run.
      // So the UV derivatives are taken at the top of main(), in uniform control
      // flow, and the LOD is chosen from them explicitly. textureGrad() is not
      // used: the macOS driver ignores its gradients and reads level 0.
      "vec2 gSpriteDx = vec2(0.0);\n"
      "vec2 gSpriteDy = vec2(0.0);\n"
      "vec4 sampleSprite(sampler2D tex, vec2 uv) {\n"
      "   vec2 size = vec2(textureSize(tex, 0));\n"
      "   float rho = max(length(gSpriteDx * size), length(gSpriteDy * size));\n"
      "   return textureLod(tex, uv, max(log2(max(rho, 1e-6)), 0.0));\n"
      "}\n"
      "\n"
      "vec4 sampleMap(sampler2D tex, vec3 n, vec2 uv) {\n"
      "   if (uMapSpace == 0 || uTriplanarBlend <= 0.001) return uIsSprite == 1 ? sampleSprite(tex, uv) : tapMap(tex, uv);\n"
      "   vec3 base;\n"
      "   if (uMapSpace == 1) {\n"
      "      vec3 sz = max(uObjHi - uObjLo, vec3(1e-5));\n"
      "      base = (vLocalPos - uObjLo) / sz;\n"
      "   } else {\n"
      "      base = vLocalPos;\n"
      "   }\n"
      "   base = mapRotate(base * uMapScale, uMapRotate) + uMapTranslate;\n"
      "   vec3 an = abs(n);\n"
      "   float sharpness = 1.0 + (1.0 - uTriplanarBlend) * 7.0;\n"
      "   vec3 w = pow(max(an, vec3(1e-4)), vec3(sharpness));\n"
      "   w /= (w.x + w.y + w.z);\n"
      "   return tapMap(tex, base.yz) * w.x + tapMap(tex, base.xz) * w.y + tapMap(tex, base.xy) * w.z;\n"
      "}\n"
      "\n"
      // Solid mode (Blender's Solid viewport shading, made here, not ported). Studio: a fixed
      // three-light rig in camera space (or turning with the world). MatCap: lighting looked up
      // from the view-space normal; the four looks are drawn in code, so there are no images.
      "vec3 matcapLook(int id, vec3 nv) {\n"
      "   vec3 l = normalize(vec3(-0.45, 0.6, 0.65));\n"
      "   float d = max(dot(nv, l), 0.0);\n"
      "   float rim = pow(1.0 - max(nv.z, 0.0), 3.0);\n"
      "   float spec = pow(max(dot(reflect(vec3(0.0, 0.0, -1.0), nv), l), 0.0), 60.0);\n"
      "   if (id == 1) {\n"
      "      float band = 0.5 + 0.5 * sin(nv.y * 4.0 + 0.6);\n"
      "      return vec3(0.08 + 0.7 * band * band + 0.25 * rim) + vec3(1.2 * spec);\n"
      "   }\n"
      "   if (id == 2) return vec3(d > 0.6 ? 1.0 : d > 0.15 ? 0.6 : 0.3) + vec3(spec > 0.5 ? 0.4 : 0.0);\n"
      "   if (id == 3) return vec3(0.12 + 0.75 * d + 0.3 * rim) + vec3(0.9 * spec);\n"
      "   return vec3(0.2 + 0.7 * d) * vec3(1.0, 0.94, 0.88) + vec3(0.15 * rim);\n"
      "}\n"
      "vec3 solidShade(vec3 n, vec2 mapUv) {\n"
      "   vec3 base;\n"
      "   if (uSolidColor == 1) base = vVertexColor;\n"
      "   else if (uSolidColor == 2) base = toLinear(uSolidSingle);\n"
      "   else if (uSolidColor == 5) base = toLinear(uObjectColor);\n"
      "   else if (uSolidColor == 3) base = 0.55 + 0.4 * cos(6.2831853 * (uDrawRandom + vec3(0.0, 0.33, 0.67)));\n"
      "   else {\n"
      "      base = toLinear(uBaseColor) * vInstanceColor * vVertexColor;\n"
      "      if (uSolidColor == 4 && uHasTexture == 1) base *= toLinear(sampleMap(uTexture, n, mapUv).rgb);\n"
      "   }\n"
      "   vec3 nv = normalize(mat3(uView) * n);\n"
      "   float sh = 1.0;\n"
      "   if (uSolidOpt.z > 0.0 && uShadowsOn == 1 && uShadowLight >= 0 && uShadowLight < uLightCount) {\n"
      "      int st = uLightType[uShadowLight];\n"
      "      vec3 sd = (st == 1 || st == 4 || st == 5) ? normalize(uLightDir[uShadowLight] - vWorldPos) : normalize(uLightDir[uShadowLight]);\n"
      "      sh = mix(1.0, shadowFactor(n, sd), uSolidOpt.z);\n"
      "   }\n"
      "   if (uSolidLighting == 2) return base * sh;\n"
      "   if (uSolidLighting == 1) return base * matcapLook(uMatcap, uSolidOpt.y > 0.5 ? vec3(-nv.x, nv.yz) : nv) * uSolidOpt.x * sh;\n"
      "   vec3 ns = nv;\n"
      "   if (uStudioWorld == 1) {\n"
      "      float c = cos(uStudioRotation), sn = sin(uStudioRotation);\n"
      "      ns = vec3(c * n.x + sn * n.z, n.y, -sn * n.x + c * n.z);\n"
      "   }\n"
      "   vec3 k = normalize(vec3(-0.5, 0.7, 0.5)), f = normalize(vec3(0.7, 0.1, 0.7)), b = normalize(vec3(0.0, 0.4, -0.9));\n"
      "   vec3 col = base * (0.22 + 0.7 * max(dot(ns, k), 0.0) + 0.25 * max(dot(ns, f), 0.0) + 0.3 * max(dot(ns, b), 0.0));\n"
      "   if (uSolidSpecular == 1) col += vec3(0.35) * pow(max(dot(reflect(vec3(0.0, 0.0, -1.0), nv), normalize(vec3(-0.5, 0.7, 0.5))), 0.0), 48.0);\n"
      "   return col * uSolidOpt.x * sh;\n"
      "}\n"
      "\n"
      "void main() {\n"
      "   if (uShadowsOn == 1 && uVelocity == 0 && (uRenderPass == 0 || uRenderPass == 8)) {\n"
      "      vec3 sp = vLightSpacePos.xyz / max(vLightSpacePos.w, 1e-6) * 0.5;\n"
      "      vec3 sx = dFdx(sp), sy = dFdy(sp);\n"
      "      float det = sx.x * sy.y - sx.y * sy.x;\n"
      "      if (abs(det) > 1e-12)\n"
      "         gShadowDzDuv = vec2(sy.y * sx.z - sx.y * sy.z, sx.x * sy.z - sx.x * sx.z) / det;\n"
      "   }\n"
      "   vec3 nNorm = normalize(vNormal);\n"
      "   if (uIsSprite == 1) {\n"
      "      vec2 uv0 = computeMapUv(nNorm);\n"
      "      gSpriteDx = dFdx(uv0);\n"
      "      gSpriteDy = dFdy(uv0);\n"
      "   }\n"
      "   if (uIsSprite == 1 && uSpriteShape == 0) {\n"
      "      vec2 d = vUv * 2.0 - 1.0;\n"
      "      if (dot(d, d) > 1.0) KILL_FRAGMENT;\n"
      "   }\n"
      "   float alpha = uOpacity;\n"
      "   if (uTextureAlpha == 1 && uHasTexture == 1) alpha *= sampleMap(uTexture, nNorm, computeMapUv(nNorm)).a;\n"
      "   if (uHasOpacityMap == 1) alpha *= sampleMap(uOpacityMap, nNorm, computeMapUv(nNorm)).r;\n"
      "   if (uAlphaCutoff > 0.0 && alpha < uAlphaCutoff) KILL_FRAGMENT;\n"
      // How far this pixel moved since the last frame, 0.5 = still; alpha 1 marks the scene.
      "   if (uVelocity == 1) {\n"
      "      vec2 d = (vCurClip.xy / vCurClip.w - vPrevClip.xy / max(vPrevClip.w, 1e-4)) * uVelocityScale;\n"
      "      if (vPrevClip.w <= 1e-4) d = vec2(0.0);\n"
      "      float l = length(d);\n"
      "      if (l > 0.5) d *= 0.5 / l;\n"
      "      fragColor = vec4(d + 0.5, 0.0, 1.0);\n"
      "      return;\n"
      "   }\n"
      "   vec3 n = nNorm;\n"
      "   if (uTwoSided == 1 && !gl_FrontFacing) n = -n;\n"
      "#ifdef INF_MRT_PASSES\n"
      "   if (alpha < uPassThreshold) KILL_FRAGMENT;\n"
      "   int mrtPassId = uObjectIndex > 0 ? uObjectIndex : uDrawSlot;\n"
      "   float mrtD = clamp((length(vWorldPos - uCamPos) - uNear) / max(0.001, uFar - uNear), 0.0, 1.0);\n"
      "   fragDepthOut = vec4(vec3(mrtD), alpha);\n"
      "   fragNormalOut = vec4(n * 0.5 + 0.5, alpha);\n"
      "   fragMaskOut = vec4(vec3(mrtPassId == uPassMask ? 1.0 : 0.0), alpha);\n"
      "   float mrtHh = fract(float(mrtPassId) * 0.618034);\n"
      "   fragIdOut = vec4(clamp(abs(fract(mrtHh + vec3(0.0, 2.0, 1.0) / 3.0) * 6.0 - 3.0) - 1.0, 0.0, 1.0) * (0.55 + 0.45 * fract(float(mrtPassId) * 0.381966)), alpha);\n"
      "   vec2 mrtMapUv = computeMapUv(n);\n"
      "#ifndef R3D_AB_NOPOM\n"
      "   {\n"
      "      vec2 pdx = dFdx(mrtMapUv), pdy = dFdy(mrtMapUv);\n"
      "      vec3 pp1 = dFdx(vWorldPos), pp2 = dFdy(vWorldPos);\n"
      "      if (uHasNormalMap == 1 && uNormalBump == 1 && uMapSpace == 0 && uFurMesh == 0 && uHair == 0 && uIsSprite == 0 && uBreakup <= 0.001) {\n"
      "         vec2 tsz = vec2(textureSize(uNormalMap, 0));\n"
      "         float rho = max(length(pdx * tsz), length(pdy * tsz));\n"
      "         float sc = 4.0 * uNormalStrength / tsz.x * (1.0 - smoothstep(4.0, 8.0, rho));\n"
      "         vec3 t = cross(pp2, n) * pdx.x + cross(n, pp1) * pdy.x, bt = cross(pp2, n) * pdx.y + cross(n, pp1) * pdy.y;\n"
      "         vec3 V = normalize(uCamPos - vWorldPos);\n"
      "         if (sc > 1e-6 && max(dot(t, t), dot(bt, bt)) > 1e-12 && dot(V, n) > 0.0) {\n"
      "            gPom = true; gPomDx = pdx; gPomDy = pdy; gPomScale = sc;\n"
      "            gPomT = normalize(t); gPomB = normalize(bt); gPomN = n;\n"
      "            mrtMapUv = pomMarch(mrtMapUv, vec3(dot(V, gPomT), dot(V, gPomB), dot(V, n)), sc);\n"
      "         }\n"
      "      }\n"
      "   }\n"
      "#endif\n"
      "   vec3 mrtBase = toLinear(uBaseColor) * vInstanceColor * vVertexColor;\n"
      "   if (uHasTexture == 1) mrtBase *= toLinear(sampleMap(uTexture, n, mrtMapUv).rgb);\n"
      // The shading modes answer the albedo pass with their own colour, as the single-pass path does.
      "   fragAlbedoOut = vec4(uShading == 1 ? n * 0.5 + 0.5 : uShading == 2 ? vec3(vUv, 0.0) : uShading == 3 ? toSrgb(mrtBase) : mrtBase, alpha);\n"
      "   return;\n"
      "#endif\n"
      // Data passes leave out what is more see-through than the threshold, the way a
      // depth or index pass cannot hold half a value.
      "   if (((uRenderPass >= 1 && uRenderPass <= 9) || uRenderPass >= 11) && alpha < uPassThreshold) KILL_FRAGMENT;\n"
      // Row 7.3 mask: white on the objects whose index is uPassMask.
      "   int passId = uObjectIndex > 0 ? uObjectIndex : uDrawSlot;\n"
      "   if (uRenderPass == 12) { fragColor = vec4(vec3(passId == uPassMask ? 1.0 : 0.0), alpha); return; }\n"
      // Row 7.3 id: one flat colour per object (its pass index, else its geometry slot), golden-ratio hues.
      "   if (uRenderPass == 13) { float hh = fract(float(passId) * 0.618034); fragColor = vec4(clamp(abs(fract(hh + vec3(0.0, 2.0, 1.0) / 3.0) * 6.0 - 3.0) - 1.0, 0.0, 1.0) * (0.55 + 0.45 * fract(float(passId) * 0.381966)), alpha); return; }\n"
      "   if (uRenderPass == 1) {\n"
      "      float d = clamp((length(vWorldPos - uCamPos) - uNear) / max(0.001, uFar - uNear), 0.0, 1.0);\n"
      "      fragColor = vec4(vec3(d), alpha);\n"
      "      return;\n"
      "   }\n"
      "   if (uRenderPass == 2) {\n"
      "      fragColor = vec4(vec3(gl_FragCoord.z), alpha);\n"
      "      return;\n"
      "   }\n"
      "   if (uRenderPass == 3) {\n"
      "      fragColor = vec4(n * 0.5 + 0.5, alpha);\n"
      "      return;\n"
      "   }\n"
      "   if (uRenderPass == 4) {\n"
      "      fragColor = vec4(vWorldPos, alpha);\n"
      "      return;\n"
      "   }\n"
      "   if (uRenderPass == 5) {\n"
      "      float m = clamp((length(vWorldPos - uCamPos) - uMistStart) / max(uMistDepth, 1e-4), 0.0, 1.0);\n"
      "      m = pow(m, uMistFalloff);\n"
      "      if (uMistHeight > 0.0) m *= clamp(1.0 - max(vWorldPos.y, 0.0) / uMistHeight, 0.0, 1.0);\n"
      "      fragColor = vec4(vec3(mix(uMistIntensity, 1.0, m)), alpha);\n"
      "      return;\n"
      "   }\n"
      // n / 255, so an 8-bit image keeps the exact integer.
      "   if (uRenderPass == 6) {\n"
      "      fragColor = vec4(vec3(float(uObjectIndex) / 255.0), alpha);\n"
      "      return;\n"
      "   }\n"
      "   if (uRenderPass == 7) {\n"
      "      vec3 e = toLinear(uEmissionColor) * uEmission;\n"
      "      if (uHasEmissionMap == 1) e *= toLinear(sampleMap(uEmissionMap, n, computeMapUv(n)).rgb);\n"
      "      fragColor = vec4(toSrgb(e), alpha);\n"
      "      return;\n"
      "   }\n"
      "   if (uRenderPass == 8) {\n"
      "      float s = 1.0;\n"
      "      if (uShadowLight >= 0 && uShadowLight < uLightCount) {\n"
      "         int t = uLightType[uShadowLight];\n"
      "         vec3 ld = (t == 1 || t == 4 || t == 5) ? normalize(uLightDir[uShadowLight] - vWorldPos) : normalize(uLightDir[uShadowLight]);\n"
      "         s = shadowFactor(n, ld);\n"
      "      }\n"
      "      fragColor = vec4(vec3(s), alpha);\n"
      "      return;\n"
      "   }\n"
      // AO: white here, the post stage writes the occlusion from depth. Environment: the
      // objects are black holes in the world behind them.
      "   if (uRenderPass == 9) { fragColor = vec4(1.0, 1.0, 1.0, alpha); return; }\n"
      "   if (uRenderPass == 10) { fragColor = vec4(0.0, 0.0, 0.0, alpha); return; }\n"
      "   if (uSolid == 1) { fragColor = vec4(toSrgb(solidShade(n, computeMapUv(n))), alpha); return; }\n"
      "   if (uShading == 1) { fragColor = vec4(n * 0.5 + 0.5, alpha); return; }\n"
      "   if (uShading == 2) { fragColor = vec4(vUv, 0.0, alpha); return; }\n"
      "\n"
      "   vec2 mapUv = computeMapUv(n);\n"
      "   {\n"
      "      vec2 pdx = dFdx(mapUv), pdy = dFdy(mapUv);\n"
      "      vec3 pp1 = dFdx(vWorldPos), pp2 = dFdy(vWorldPos);\n"
      "#ifndef R3D_AB_NOPOM\n"
      "      if (uHasNormalMap == 1 && uNormalBump == 1 && uMapSpace == 0 && uFurMesh == 0 && uHair == 0 && uIsSprite == 0 && uBreakup <= 0.001) {\n"
      "         vec2 tsz = vec2(textureSize(uNormalMap, 0));\n"
      "         float rho = max(length(pdx * tsz), length(pdy * tsz));\n"
      "         float sc = 4.0 * uNormalStrength / tsz.x * (1.0 - smoothstep(4.0, 8.0, rho));\n"
      "         vec3 t = cross(pp2, n) * pdx.x + cross(n, pp1) * pdy.x, bt = cross(pp2, n) * pdx.y + cross(n, pp1) * pdy.y;\n"
      "         vec3 V = normalize(uCamPos - vWorldPos);\n"
      "         if (sc > 1e-6 && max(dot(t, t), dot(bt, bt)) > 1e-12 && dot(V, n) > 0.0) {\n"
      "            gPom = true; gPomDx = pdx; gPomDy = pdy; gPomScale = sc;\n"
      "            gPomT = normalize(t); gPomB = normalize(bt); gPomN = n;\n"
      "            mapUv = pomMarch(mapUv, vec3(dot(V, gPomT), dot(V, gPomB), dot(V, n)), sc);\n"
      "         }\n"
      "      }\n"
      "#endif\n"
      "   }\n"
      "   vec3 base = toLinear(uBaseColor) * vInstanceColor * vVertexColor;\n"
      "   if (uHasTexture == 1) base *= toLinear(sampleMap(uTexture, n, mapUv).rgb);\n"
      "   if (uShading == 3) { fragColor = vec4(toSrgb(base), alpha); return; }\n"
      // Row 7.3 albedo: the first-hit base colour with its maps, linear.
      "   if (uRenderPass == 11) { fragColor = vec4(base, alpha); return; }\n"
      "\n"
      "   vec3 viewDir = normalize(uCamPos - vWorldPos);\n"
      "   float rough = uRoughness;\n"
      "   if (uHasRoughnessMap == 1) rough *= sampleMap(uRoughnessMap, n, mapUv).r;\n"
      "   rough = clamp(rough, 0.045, 1.0);\n"
      "   float metal = uMetallic;\n"
      "   if (uHasMetallicMap == 1) metal *= sampleMap(uMetallicMap, n, mapUv).r;\n"
      "   metal = clamp(metal, 0.0, 1.0);\n"
      // Hair shades a Fur mesh's strands only (the skin keeps the material); the strand reads as its albedo under diffuse light.
      "   bool hairHere = uHair == 1 && (uFurMesh == 0 || gl_PrimitiveID >= uRibbonPrim);\n"
      "   if (hairHere) { base = hairAlbedo(uHairSigma, uHairRadial) * vInstanceColor * vVertexColor; metal = 0.0; }\n"
      // A fur mesh skips the normal map: on ribbons it means nothing, and on the skin under the coat it lights bumps the coat hides.
      "   if (uHasNormalMap == 1 && uFurMesh == 0 && !hairHere) n = applyNormalMap(n, mapUv);\n"
      // Hair: the vertex normal is the strand (Fur's Tangent normals); the ribbon's face toward us carries the rest.
      "   vec3 hT = normalize(vNormal);\n"
      "   if (hairHere) { vec3 gN = cross(dFdx(vWorldPos), dFdy(vWorldPos)); if (dot(gN, gN) > 1e-20) { gN = normalize(gN); n = dot(gN, viewDir) < 0.0 ? -gN : gN; } }\n"
      "   float ao = (uHasAoMap == 1) ? sampleMap(uAoMap, n, mapUv).r : 1.0;\n"
      "   float cc = uClearcoat;\n"
      "   if (uHasClearcoatMap == 1) cc *= sampleMap(uClearcoatMap, n, mapUv).r;\n"
      "   float sh = uSheen;\n"
      "   if (uHasSheenMap == 1) sh *= sampleMap(uSheenMap, n, mapUv).r;\n"
      "   float trans = uTransmission;\n"
      "   if (uHasTransmissionMap == 1) trans *= sampleMap(uTransmissionMap, n, mapUv).r;\n"
      "#ifdef INF_NO_SPEC_MAP\n"
      "   float specMap = 1.0;\n"
      "#else\n"
      "   float specMap = (uHasSpecularMap == 1) ? sampleMap(uSpecularMap, n, mapUv).r : 1.0;\n"
      "#endif\n"
      "   vec3 emiss = toLinear(uEmissionColor) * uEmission;\n"
      "   if (uHasEmissionMap == 1) emiss *= toLinear(sampleMap(uEmissionMap, n, mapUv).rgb);\n"
      // Field material program (row 1.3): after the maps; it replaces what it writes. Its tangent-space normal goes
      // through the cotangent frame of the mesh uv, its height is a bump by the surface gradient
      // (n' = |det| n - sign(det) (dh/dx r1 + dh/dy r2)); derivatives come before the cut.
      "#if FLD_MAT_ANY\n"
      "   if (uFldProgram > 0.5) {\n"
      "      FldMat o;\n"
      "      o.base = base; o.roughness = rough; o.metallic = metal; o.normal = vec3(0.0, 0.0, 1.0); o.height = 0.0;\n"
      "      o.emission = emiss; o.opacity = alpha; o.mask = 1.0;\n"
      "      o.prm0 = uFldPrm[0]; o.prm1 = uFldPrm[1]; o.prm2 = uFldPrm[2]; o.prm3 = uFldPrm[3];\n"
      "      fldMatDispatch(int(uFldProgram + 0.5), o, vLocalPos, n, vUv, uFldTime, vWorldPos, normalize(uCamPos - vWorldPos), vec4(gl_FrontFacing ? 0.0 : 1.0, 0.0, vWear.x, vWear.y), vec4(vWear.z, 0.0, 0.0, 0.0));\n"
      "      vec3 dp1 = dFdx(vWorldPos), dp2 = dFdy(vWorldPos);\n"
      "      vec2 duv1 = dFdx(vUv), duv2 = dFdy(vUv);\n"
      "      float dhx = dFdx(o.height), dhy = dFdy(o.height);\n"
      "      base = o.base; rough = clamp(o.roughness, 0.045, 1.0); metal = clamp(o.metallic, 0.0, 1.0);\n"
      "      emiss = o.emission; alpha = o.opacity;\n"
      "      if (o.mask < 0.5 || (uAlphaCutoff > 0.0 && alpha < uAlphaCutoff)) KILL_FRAGMENT;\n"
      "      if (!hairHere) {\n"
      "         vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);\n"
      "         vec3 t = dp2perp * duv1.x + dp1perp * duv2.x, bt = dp2perp * duv1.y + dp1perp * duv2.y;\n"
      "         if (max(dot(t, t), dot(bt, bt)) > 1e-12) { t = normalize(t); bt = normalize(bt); }\n"
      "         else { t = abs(n.z) < 0.999 ? normalize(cross(n, vec3(0.0, 0.0, 1.0))) : normalize(cross(n, vec3(1.0, 0.0, 0.0))); bt = normalize(cross(n, t)); }\n"
      "         n = normalize(t * o.normal.x + bt * o.normal.y + n * o.normal.z);\n"
      "         vec3 r1 = cross(dp2, n), r2 = cross(n, dp1);\n"
      "         float det = dot(dp1, r1);\n"
      "         vec3 nb = abs(det) * n - sign(det) * (dhx * r1 + dhy * r2);\n"
      "         if (dot(nb, nb) > 1e-30) n = normalize(nb);\n"
      "      }\n"
      "   }\n"
      "#endif\n"
      "\n"
      "   float nDotV = max(dot(n, viewDir), 1e-4);\n"
      "   vec3 shN = n;\n"   // row 5.1: the sheen lobe leans along the uv tangent
      "   if (uSheenDir != 0.0) { vec3 shT, shB; getCotangentFrame(n, vWorldPos, vUv, shT, shB); shN = sheenTilt(n, shT, uSheenDir); }\n"
      "   float shNV = max(dot(shN, viewDir), 1e-4);\n"
      "   float shMax = sh * max(uSheenColor.r, max(uSheenColor.g, uSheenColor.b));\n"
      "   float shEv = shMax > 0.0 ? sheenE(shNV, uSheenRoughness) : 0.0;\n"
      "   float shBase = 1.0 - shMax * shEv;\n"
      "   float iorF0 = pow((uIor - 1.0) / (uIor + 1.0), 2.0);\n"
      "   vec3 dielectricF0 = vec3(clamp(iorF0 * 2.0 * uSpecular * specMap, 0.0, 1.0));\n"
      "   vec3 f0 = mix(dielectricF0, base, metal);\n"
      "   vec3 col = vec3(0.0);\n"
      "   vec3 glassSpec = vec3(0.0);\n"
      "\n"
      // The clearcoat is a layer on top: what it reflects at this angle never reaches the base,
      // so the base is dimmed by that much (not by a fixed half), and the coat mirrors the world too.
      "   float ccRough = clamp(uClearcoatRoughness, 0.02, 1.0);\n"
      "   float ccFv = 0.04 + 0.96 * pow(1.0 - nDotV, 5.0);\n"
      "   float ccAtten = 1.0 - cc * ccFv;\n"
      "   vec3 tangent, bitangent;\n"
      "   getCotangentFrame(n, vWorldPos, mapUv, tangent, bitangent);\n"
      "   if (abs(uAnisotropy) > 0.001) {\n"
      "      float rotRad = uAnisotropyRotation * 3.1415927;\n"   // the lobe repeats every half turn
      "      vec3 tRot = normalize(tangent * cos(rotRad) + bitangent * sin(rotRad));\n"
      "      bitangent = normalize(cross(n, tRot));\n"
      "      tangent = tRot;\n"
      "   }\n"
      "\n"
      "   vec3 floorBounce = vec3(0.0);\n"
      // Subsurface (C9): light bleeds past the terminator by how far it scatters against how sharply the surface
      // curves there, per channel: w = K * radius * curvature, diffuse (N.L + w) / (1 + w)^2 (energy conserving).
      "   vec3 ssW = vec3(0.0);\n"
      "   if (uSubsurface > 0.0) {\n"
      "      vec3 sdn1 = dFdx(n), sdn2 = dFdy(n), sdp1 = dFdx(vWorldPos), sdp2 = dFdy(vWorldPos);\n"
      "      float kap = sqrt((dot(sdn1, sdn1) + dot(sdn2, sdn2)) / max(dot(sdp1, sdp1) + dot(sdp2, sdp2), 1e-12));\n"
      "      ssW = clamp(uSssK * uSssRadius * kap, 0.0, 1.0);\n"
      "   }\n"
      "   float frontD = (1.0 - uSubsurface) * (1.0 - uTranslucency);\n"
      "   vec3 kD0 = (vec3(1.0) - f0) * (1.0 - metal) * ccAtten;\n"
      // Material passes (Blender's Diffuse / Glossy / Transmission / Subsurface): each light term as light reaching
      // the surface, the matching Color pass the factor it is multiplied by, so Direct * Color is that share.
      "   vec3 pDD = vec3(0.0), pGD = vec3(0.0), pTD = vec3(0.0), pSD = vec3(0.0);\n"
      "   for (int i = 0; i < 64; i++) {\n"
      "      if (i >= uLightCount) break;\n"
      "      if (i < 32 && (uLightMask & (1 << i)) == 0) continue;\n"
      "      if (uLightType[i] == 3) {\n"
      "         col += base * (1.0 - metal) * toLinear(uLightColor[i]) * uLightIntensity[i] * uLightTerms[i].x;\n"
      "         continue;\n"
      "      }\n"
      "      vec3 lightDir;\n"
      "      float attenuation = 1.0;\n"
      "      vec3 shadeDir = vec3(0.0);\n"
      "      if (uLightType[i] == 5) {\n"
      "         // Rectangle light facing the origin. The direction used for shading is the point of the\n"
      "         // rectangle nearest the mirror ray (the representative-point method), so a bigger panel\n"
      "         // gives a broader, softer highlight; one-sided, no light leaves the back.\n"
      "         vec3 lp = uLightDir[i];\n"
      "         vec3 fwd = uLightAim[i];\n"
      "         vec3 rgt = cross(vec3(0.0, 1.0, 0.0), fwd);\n"
      "         rgt = (dot(rgt, rgt) < 1e-4) ? vec3(1.0, 0.0, 0.0) : normalize(rgt);\n"
      "         vec3 upv = cross(fwd, rgt);\n"
      "         vec2 half2 = 0.5 * uLightArea[i];\n"
      "         vec3 refl = reflect(-viewDir, n);\n"
      "         float rf = dot(refl, fwd);\n"
      // rf never reaches 0, so the nearest point slides as the mirror ray turns away from the panel
      // instead of jumping back under the surface, which drew a hard line across a floor.
      "         float tHit = dot(lp - vWorldPos, fwd) / min(rf, -0.05);\n"
      "         vec3 hit = vWorldPos + refl * max(tHit, 0.0);\n"
      "         vec3 rel = hit - lp;\n"
      "         vec2 q = clamp(vec2(dot(rel, rgt), dot(rel, upv)), -half2, half2);\n"
      // Area shape 1 (packed in the spot-angle slot): a disc or ellipse, so the nearest point is held inside it.
      "         if (uLightSpotAngle[i] > 0.5) { vec2 e = q / half2; float el = length(e); if (el > 1.0) q /= el; }\n"
      "         vec3 nearP = lp + rgt * q.x + upv * q.y;\n"
      "         lightDir = normalize(nearP - vWorldPos);\n"
      // The highlight comes from that point; the diffuse comes from the panel as a whole. Shading
      // it from the moving point printed the rectangle's clamp lines across floors and spheres.
      "         vec3 toCentre = lp - vWorldPos;\n"
      "         float dist = length(toCentre);\n"
      "         shadeDir = toCentre / max(dist, 1e-4);\n"
      "         attenuation = lightFalloff(dist, uLightTerms[i].w);\n"
      "         attenuation *= clamp(dot(-shadeDir, fwd) * 4.0, 0.0, 1.0);\n"
      // Spread: every point of the panel casts its own cone, so average it over a 3x3 grid of the panel.
      "         if (uLightSpotPenumbra[i] < 179.5) {\n"
      "            float ks = 0.0;\n"
      "            for (int gy = -1; gy <= 1; ++gy) for (int gx = -1; gx <= 1; ++gx) {\n"
      "               vec2 g = vec2(float(gx), float(gy)) * 0.6667 * half2;\n"
      "               if (uLightSpotAngle[i] > 0.5 && gx != 0 && gy != 0) g *= 0.7071;\n"
      "               vec3 dp = normalize(vWorldPos - (lp + rgt * g.x + upv * g.y));\n"
      "               ks += areaSpreadK(uLightSpotPenumbra[i], dot(dp, fwd));\n"
      "            }\n"
      "            attenuation *= ks / 9.0;\n"
      "         }\n"
      "         if (uLightCutoff[i] > 0.0 && dist > uLightCutoff[i]) attenuation = 0.0;\n"
      "      } else if (uLightType[i] == 1 || uLightType[i] == 4) {\n"
      "         vec3 toLight = uLightDir[i] - vWorldPos;\n"
      "         float dist = length(toLight);\n"
      "         lightDir = toLight / max(dist, 1e-4);\n"
      "         attenuation = lightFalloff(dist, uLightTerms[i].w);\n"
      "         if (uLightCutoff[i] > 0.0 && dist > uLightCutoff[i]) attenuation = 0.0;\n"
      "         if (uLightType[i] == 4) {\n"
      "            vec3 spotDir = uLightAim[i];\n"
      "            float cosCur = spotCos(-lightDir, spotDir, uLightSpotAngle[i]);\n"
      "            float cosOuter = cos(radians(abs(uLightSpotAngle[i])));\n"
      // Blender's spot: the cosine to the axis inside the cone, and the blend a smoothstep over the
      // last blend * (1 - cos half-angle) of that cosine (Cycles' spot_attenuation).
      "            float smoothW = (1.0 - cosOuter) * uLightSpotPenumbra[i];\n"
      "            float spotAtten = cosCur > cosOuter ? cosCur : 0.0;\n"
      "            if (smoothW > 0.0) spotAtten *= smoothstep(0.0, smoothW, cosCur - cosOuter);\n"
      "            attenuation *= spotAtten;\n"
      "         }\n"
      "         if (uLightArea[i].y > 0.5) {\n"
      "            int ir = (int(uLightArea[i].y + 0.5) - 1) * 32;\n"
      "            float th = acos(clamp(dot(-lightDir, uLightAim[i]), -1.0, 1.0)) * (31.0 / 3.14159265);\n"
      "            int v0 = min(int(th), 30), k0 = ir + v0, k1 = k0 + 1;\n"
      "            attenuation *= max(mix(uIesTab[k0 >> 2][k0 & 3], uIesTab[k1 >> 2][k1 & 3], th - float(v0)), 0.0);\n"
      "         }\n"
      "      } else {\n"
      "         lightDir = normalize(uLightDir[i]);\n"
      "      }\n"
      // Fog (row 4.1): light reaching the surface crosses the medium (a sun all the way, a lamp up to itself).
      "      if (uFog.x > 0.0) attenuation *= exp(-fogLightOD(vWorldPos, lightDir, (uLightType[i] == 0 || uLightType[i] == 2) ? 1e4 : length(uLightDir[i] - vWorldPos)));\n"
      "      vec3 halfway = normalize(lightDir + viewDir);\n"
      "      if (uLightType[i] != 5) shadeDir = lightDir;\n"
      "      float nDotL;\n"
      "      if (uLightType[i] == 2) {\n"
      "         const float wrap = 0.35;\n"
      "         nDotL = max((dot(n, lightDir) + wrap) / (1.0 + wrap), 0.0);\n"
      "      } else {\n"
      "         nDotL = max(dot(n, shadeDir), 0.0);\n"
      "      }\n"
      "      if (hairHere) {\n"
      "         vec3 hRad = toLinear(uLightColor[i]) * uLightIntensity[i] * attenuation;\n"
      "         float hSh = (i == uShadowLight) ? shadowFactor(dot(n, shadeDir) < 0.0 ? -n : n, shadeDir) : 1.0;\n"
      "         floorBounce += hRad * max(lightDir.y, 0.0) * uLightTerms[i].x;\n"
      "         col += hairAvg(viewDir, shadeDir, hT, uHairSigma, clamp(uRoughness, 0.02, 1.0), uHairRadial, uHairShift, uIor) * hRad * hSh * uLightTerms[i].x * (uFurMesh == 1 ? 0.4 : 1.0);\n"
      "         continue;\n"
      "      }\n"
      // The subsurface and translucent shares of the diffuse; the plain Lambert share is frontD below. The wrap band
      // past the terminator is unshadowed (the shadow map has no thickness); the back side reads it from behind.
      "      float nlS = dot(n, shadeDir);\n"
      "      if (uSubsurface > 0.0 || uTranslucency > 0.0) {\n"
      "         vec3 rX = toLinear(uLightColor[i]) * uLightIntensity[i] * attenuation;\n"
      "         float sF = (i == uShadowLight && nlS > 0.0) ? shadowFactor(n, shadeDir) : 1.0;\n"
      "         vec3 dX = (1.0 - uTranslucency) * uSubsurface * max(vec3(nlS) + ssW, 0.0) / ((1.0 + ssW) * (1.0 + ssW)) * sF;\n"
      "         vec3 dT = (uTranslucency > 0.0 && nlS < 0.0) ? vec3(uTranslucency * (-nlS) * ((i == uShadowLight) ? shadowFactor(-n, shadeDir) : 1.0)) : vec3(0.0);\n"
      "         float pRib = (gl_PrimitiveID >= uRibbonPrim ? 0.4 : 1.0) * uLightTerms[i].x / 3.14159265;\n"
      "         pSD += (vec3(1.0) - f0) * ccAtten * dX * rX * pRib;\n"
      "         pTD += (vec3(1.0) - f0) * ccAtten * dT * rX * pRib;\n"
      "         dX += dT;\n"
      "         col += kD0 * base / 3.14159265 * dX * rX * uLightTerms[i].x * (gl_PrimitiveID >= uRibbonPrim ? 0.4 : 1.0);\n"
      "      }\n"
      "      if (nDotL <= 0.0) continue;\n"
      "      float nDotH = max(dot(n, halfway), 0.0);\n"
      "\n"
      "      float d;\n"
      "      if (abs(uAnisotropy) > 0.001) {\n"
      "         d = distributionAnisotropic(halfway, n, tangent, bitangent, rough, uAnisotropy);\n"
      "      } else {\n"
      "         d = distributionGGX(nDotH, rough);\n"
      "      }\n"
      "      float g = R3D_G2(nDotV, nDotL, rough);\n"
      "      vec3 f = fresnelSchlick(max(dot(halfway, viewDir), 0.0), f0);\n"
      "      if (uIridescence > 0.0) {\n"
      "         f *= thinFilmGain(nDotV, uIridescenceIor, uIridescenceThickness, f0, uIridescence);\n"
      "      }\n"
      "      vec3 specular = (d * g * f) / max(4.0 * nDotV * nDotL, 1e-7);\n"
      "      specular *= ggxMs(f0, rough, nDotV);\n"
      "\n"
      // Every term is finite (ccRough >= 0.02), so with no clearcoat the lobe
      // is exactly 0 and skipping it changes no pixel - it is a GGX, two
      // Schlicks and a pow per light per pixel on every draw otherwise.
      "      float clearcoatSpec = 0.0;\n"
      "      if (cc != 0.0) {\n"
      "         float ccD = distributionGGX(nDotH, ccRough);\n"
      "         float ccG = R3D_G2(nDotV, nDotL, ccRough);\n"
      "         float ccF = 0.04 + 0.96 * pow(clamp(1.0 - max(dot(halfway, viewDir), 0.0), 0.0, 1.0), 5.0);\n"
      "         clearcoatSpec = (ccD * ccG * ccF) / max(4.0 * nDotV * nDotL, 1e-7) * cc;\n"
      "      }\n"
      "\n"
      "      vec3 sheenSpec = vec3(0.0);\n"
      "      float shK = 1.0;\n"
      "      if (sh > 0.0) {\n"
      "         shK = shBase;\n"  // Cycles scales the base by the sheen albedo at the view angle only
      "         float shL = uSheenDir != 0.0 ? max(dot(shN, lightDir), 0.0) : nDotL;\n"
      "         sheenSpec = uSheenColor * sh * sheenLtc(shL, shNV, dot(lightDir, viewDir), uSheenRoughness) * (uSheenDir != 0.0 ? shL / max(nDotL, 1e-4) : 1.0);\n"
      "      }\n"
      "\n"
      "      vec3 kD = (vec3(1.0) - f) * (1.0 - metal) * ccAtten;\n"
      "      vec3 radiance = toLinear(uLightColor[i]) * uLightIntensity[i] * attenuation;\n"
      "      float shadow = (i == uShadowLight) ? shadowFactor(n, shadeDir) : 1.0;\n"
      "      if (gPom) shadow *= pomShadow(mapUv, vec3(dot(lightDir, gPomT), dot(lightDir, gPomB), dot(lightDir, gPomN)));\n"
      // Floor bounce, no scene lookup: the light that reaches a floor under the point, at grey 0.5, lights
      // the normals that face down in proportion to how far down they face.
      "      floorBounce += radiance * max(lightDir.y, 0.0) * uLightTerms[i].x;\n"
      "      col += ((kD * base / 3.14159265 * frontD * uLightTerms[i].x + specular * ccAtten * uLightTerms[i].y) * shK + (vec3(clearcoatSpec) + sheenSpec) * uLightTerms[i].y) * radiance * nDotL * shadow * (gl_PrimitiveID >= uRibbonPrim ? 0.4 : 1.0);\n"
      "      if (uRenderPass >= 14) {\n"
      "         vec3 pL = radiance * nDotL * shadow * (gl_PrimitiveID >= uRibbonPrim ? 0.4 : 1.0);\n"
      "         pDD += (vec3(1.0) - f) * ccAtten / 3.14159265 * frontD * uLightTerms[i].x * shK * pL;\n"
      "         pGD += ((specular * ccAtten * shK + vec3(clearcoatSpec) + sheenSpec) * uLightTerms[i].y) * pL;\n"
      "      }\n"
      "      if (trans > 0.0) glassSpec += (specular + vec3(clearcoatSpec)) * radiance * nDotL * shadow * uLightTerms[i].z;\n"
      "   }\n"
      "\n"
      "   if (uHasProbes == 0) col += base / 3.14159265 * floorBounce * (0.25 * (1.0 - n.y)) * (1.0 - metal) * ccAtten * ao;\n"
      "   vec3 reflectDir = reflect(-viewDir, n);\n"
      "   vec3 probeR;\n"
      "   vec3 irradiance = probeIrr(vWorldPos, n, reflectDir, probeR) * toLinear(uAmbient) * 3.0;\n"
      // Raster has no strand self-shadowing: a strand's light, averaged root (buried) to tip (open), is ~0.4 of an open
      // surface's, and what reaches it inside the coat has bounced off other strands (tinted by their colour).
      "   if (gl_PrimitiveID >= uRibbonPrim) irradiance *= 0.4 * base;\n"
      "   vec3 reflection = sampleEnv(reflectDir, rough);\n"
      // Reflections start from the probes' light along the mirror direction; the world's sharp detail
      // over its blur is added in the share of the world the probes see that way.
      "   float specVis = 1.0;\n"
      "   vec3 envBlurR = sampleEnv(reflectDir, 1.0);\n"
      "   if (uHasProbes == 1) {\n"
      "      const vec3 lw = vec3(0.2126, 0.7152, 0.0722);\n"
      "      specVis = clamp(dot(probeR, lw) / max(dot(envBlurR, lw), 1e-4), 0.0, 1.0);\n"
      "      reflection = max(probeR + (reflection - envBlurR) * specVis, vec3(0.0));\n"
      "   }\n"
      "   vec3 fAmbient = fresnelSchlickRoughness(nDotV, f0, rough);\n"
      "   if (uIridescence > 0.0) {\n"
      "      fAmbient *= thinFilmGain(nDotV, uIridescenceIor, uIridescenceThickness, f0, uIridescence);\n"
      "   }\n"
      "   col += ((vec3(1.0) - fAmbient) * (1.0 - metal) * base * shBase + uSheenColor * (sh * shEv)) * irradiance * ao * ccAtten;\n"
      "   col += reflection * fAmbient * ao * ccAtten * shBase;\n"
      "   if (cc != 0.0) col += (uHasProbes == 1 ? max(probeR + (sampleEnv(reflectDir, ccRough) - envBlurR) * specVis, vec3(0.0)) : sampleEnv(reflectDir, ccRough)) * (cc * ccFv) * ao;\n"
      "   glassSpec += reflection * fAmbient * ao;\n"
      "\n"
      "   col += base * pow(1.0 - nDotV, 3.0) * uRim;\n"
      "   col += emiss;\n"
      // Material passes (14-25), linear like Albedo: Diffuse, Glossy, Transmission, Subsurface; Direct, Indirect, Color.
      "   if (uRenderPass >= 14 && uRenderPass <= 25) {\n"
      "      int pk = uRenderPass - 14, grp = pk / 3, part = pk - grp * 3;\n"
      "      vec3 dCol = base * (1.0 - metal);\n"
      "      vec3 gCol = max(f0, vec3(1e-3));\n"
      "      vec3 tCol = trans * mix(vec3(1.0), base, 0.4);\n"
      "      vec3 sCol = uSubsurface > 0.0 ? dCol : vec3(0.0);\n"
      "      vec3 ambD = (vec3(1.0) - fAmbient) * shBase * irradiance * ao * ccAtten;\n"
      "      if (uHasProbes == 0) ambD += floorBounce * (0.25 * (1.0 - n.y)) / 3.14159265 * ccAtten * ao;\n"
      "      vec3 ambG = reflection * fAmbient * ao * ccAtten * shBase + uSheenColor * (sh * shEv) * irradiance * ao * ccAtten;\n"
      "      if (cc != 0.0) ambG += sampleEnv(reflectDir, ccRough) * (cc * ccFv) * ao;\n"
      "      vec3 tInd = vec3(0.0);\n"
      "      if (trans > 0.0) {\n"
      "         vec4 cA = uViewProj * vec4(vWorldPos, 1.0), cB = uViewProj * vec4(vWorldPos + n * 0.1, 1.0);\n"
      "         vec2 bd = (cB.xy / max(cB.w, 1e-5) - cA.xy / max(cA.w, 1e-5)) * 0.5;\n"
      "         vec2 ruv = clamp(gl_FragCoord.xy / uScreenSize + bd * ((uIor - 1.0) * 4.0 * trans), 0.0, 1.0);\n"
      "         tInd = toLinear(textureLod(uSceneColor, ruv, sqrt(clamp(uTransmissionRoughness, 0.0, 1.0)) * uSceneMaxLod).rgb) * (vec3(1.0) - fAmbient);\n"
      "      }\n"
      "      vec3 v = vec3(0.0);\n"
      "      if (grp == 0) v = part == 0 ? pDD : part == 1 ? ambD * (1.0 - uSubsurface) : dCol;\n"
      "      else if (grp == 1) v = part == 0 ? pGD / gCol : part == 1 ? ambG / gCol : gCol;\n"
      "      else if (grp == 2) v = part == 0 ? pTD : part == 1 ? tInd : tCol;\n"
      "      else v = part == 0 ? pSD : part == 1 ? ambD * uSubsurface : sCol;\n"
      "      fragColor = vec4(v, alpha);\n"
      "      return;\n"
      "   }\n"
      "\n"
      // Fog (row 4.1): single scattering of the sun along the view through the box, 12 jittered steps; at each the
      // sun's shadow map gives the shaft and its own path through the medium dims it. Same shape as Metal's fogShape.
      "   if (uFog.x > 0.0) {\n"
      "      vec3 fd = vWorldPos - uCamPos; float fl = length(fd); fd /= max(fl, 1e-6);\n"
      "      vec3 inv = 1.0 / mix(fd, vec3(1e-12), lessThan(abs(fd), vec3(1e-12)));\n"
      "      vec3 ta = (uFogLo - uCamPos) * inv, tb = (uFogHi - uCamPos) * inv;\n"
      "      vec3 tn = min(ta, tb), tf = max(ta, tb);\n"
      "      float t0 = max(max(tn.x, tn.y), max(tn.z, 0.0)), t1 = min(min(tf.x, tf.y), min(tf.z, fl));\n"
      "      if (t1 > t0) {\n"
      "         float st = (t1 - t0) / 12.0;\n"
      "         float jit = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
      "         float od = 0.0; vec3 fin = vec3(0.0);\n"
      "         for (int k = 0; k < 12; k++) {\n"
      "            vec3 p = uCamPos + fd * (t0 + (float(k) + jit) * st);\n"
      "            float dk = fogShapeGL(p);\n"
      "            float Tv = exp(-(od + uFog.x * dk * jit * st));\n"
      "            od += uFog.x * dk * st;\n"
      "            if (dk <= 0.0) continue;\n"
      // Skylight scattered in: the world's blurred zenith (horizon colour for a gradient world), dimmed by the fog above.
      "            fin += dk * Tv * sampleEnv(vec3(0.0, 1.0, 0.0), 1.0) * exp(-fogLightOD(p, vec3(0.0, 1.0, 0.0), 1e4));\n"
      "            for (int i = 0; i < 8; i++) {\n"
      "               if (i >= uLightCount) break;\n"
      "               if (uLightType[i] != 0 && uLightType[i] != 2) continue;\n"
      "               vec3 ld = normalize(uLightDir[i]);\n"
      "               float vis = 1.0;\n"
      "               if (i == uShadowLight && uShadowsOn != 0) {\n"
      "                  vec4 lp = uLightViewProj * vec4(p, 1.0);\n"
      "                  vec3 pr = lp.xyz / max(lp.w, 1e-6) * 0.5 + 0.5;\n"
      "                  if (pr.z <= 1.0 && all(greaterThanEqual(pr.xy, vec2(0.0))) && all(lessThanEqual(pr.xy, vec2(1.0))))\n"
      "                     vis = mix(1.0, texture(uShadowMap, vec3(pr.xy, pr.z - uShadowBias)), uShadowStrength);\n"
      "               }\n"
      "               if (vis <= 0.0) continue;\n"

      "               float g = uFog.y, c = dot(ld, fd);\n"
      "               float ph = (1.0 - g * g) / (12.5663706 * pow(max(1.0 + g * g - 2.0 * g * c, 1e-4), 1.5));\n"
      "               fin += dk * Tv * vis * exp(-fogLightOD(p, ld, 1e4)) * ph * toLinear(uLightColor[i]) * uLightIntensity[i];\n"
      "            }\n"
      "         }\n"
      // Multiple scattering, as Metal's vis pass: 1 / (1 - a (1 - exp(-sigma D))), D the box's smallest extent.
      "         vec3 fe = uFogHi - uFogLo;\n"
      "         vec3 ms = 1.0 / (1.0 - uFogColor * (1.0 - exp(-uFog.x * mix(1.0, 0.2, uFog.z) * min(fe.x, min(fe.y, fe.z)))));\n"
      "         col = col * exp(-od) + fin * (uFog.x * st) * uFogColor * ms;\n"
      "      }\n"
      "   }\n"
      "   col = toneDisplay(col * uExposure);\n"
      "   col = toSrgb(col) + ditherOffset();\n"
      "\n"
      "   if (trans > 0.0) {\n"
      "      vec4 clipA = uViewProj * vec4(vWorldPos, 1.0);\n"
      "      vec4 clipB = uViewProj * vec4(vWorldPos + n * 0.1, 1.0);\n"
      "      vec2 uvA = (clipA.xy / max(clipA.w, 1e-5)) * 0.5 + 0.5;\n"
      "      vec2 uvB = (clipB.xy / max(clipB.w, 1e-5)) * 0.5 + 0.5;\n"
      "      vec2 bendDir = uvB - uvA;\n"
      "      float bendStrength = (uIor - 1.0) * 4.0 * trans;\n"
      "      vec2 refractUv = clamp(gl_FragCoord.xy / uScreenSize + bendDir * bendStrength, 0.0, 1.0);\n"
      // sqrt: the blur is spread over the whole slider instead of its last quarter.
      "      float lod = sqrt(clamp(uTransmissionRoughness, 0.0, 1.0)) * uSceneMaxLod;\n"
      "      vec3 refracted;\n"
      "      if (uDispersion > 0.001) {\n"
      "         vec2 dispOffset = bendDir * (uDispersion * 1.2);\n"   // a few pixels at full, not sub-pixel
      "         float r = textureLod(uSceneColor, clamp(refractUv - dispOffset, 0.0, 1.0), lod).r;\n"
      "         float g = textureLod(uSceneColor, refractUv, lod).g;\n"
      "         float b = textureLod(uSceneColor, clamp(refractUv + dispOffset, 0.0, 1.0), lod).b;\n"
      "         refracted = vec3(r, g, b) * mix(vec3(1.0), toSrgb(base), 0.4);\n"
      "      } else {\n"
      "         refracted = textureLod(uSceneColor, refractUv, lod).rgb * mix(vec3(1.0), toSrgb(base), 0.4);\n"
      "      }\n"
      // The surface still reflects: light reflected at the rim does not pass through, and the
      // highlights go on top of what is seen through it, added as light rather than as display values.
      "      col = mix(col, refracted * (vec3(1.0) - fAmbient), trans);\n"
      "      col = toSrgb(toLinear(col) + toneDisplay(glassSpec * uExposure) * trans);\n"
      "   }\n"
      "   fragColor = uWire == 1 ? vec4(0.0, 0.0, 0.0, 1.0) : vec4(col, alpha);\n"
      "}\n";
}

// ================================================================ Geometry

const std::vector<std::string>& GeometryNode::ShapeNames() { return kShapeNames; }
const std::vector<std::string>& GeometryNode::ShadingNames() { return kShadingNames; }

// The Hair model's uniforms (the shader shades a Fur mesh's strands with it, the skin with the rest of the material).
// Subsurface radius per channel in scene units (Blender's Subsurface Radius times Scale, as blender_scene.py maps it).
static void SetSssUniforms(GLuint prog, const Material& m)
{
   float r[3];
   for (int k = 0; k < 3; k++)
      r[k] = std::max(m.subsurfaceColor[k], 0.0f) * 0.2f * std::max(m.subsurfaceRadius, 0.0f);
   glUniform3fv(INFINITE_UNIFORM_LOC(prog, "uSssRadius"), 1, r);
   glUniform1f(INFINITE_UNIFORM_LOC(prog, "uTranslucency"), std::clamp(m.translucency, 0.0f, 1.0f));
   glUniform1f(INFINITE_UNIFORM_LOC(prog, "uSssK"), 4.0f); // curvature wrap gain, fitted on mat_subsurface (as live SSS_K)
}

static void SetHairUniforms(GLuint prog, const Material& m)
{
   glUniform1i(INFINITE_UNIFORM_LOC(prog, "uHair"), m.hair ? 1 : 0);
   if (!m.hair)
      return;
   float lc[3], lt[3], sa[3];
   for (int k = 0; k < 3; k++)
   {
      lc[k] = ColorSpace::SrgbToLinear(m.color[k]);
      lt[k] = ColorSpace::SrgbToLinear(m.hairTint[k]);
   }
   const float bn = std::clamp(m.radialRoughness, 0.02f, 1.0f);
   r3dhair::Sigma(m.hair, m.melanin, m.melaninRedness, lc, lt, bn, sa);
   glUniform3fv(INFINITE_UNIFORM_LOC(prog, "uHairSigma"), 1, sa);
   glUniform1f(INFINITE_UNIFORM_LOC(prog, "uHairRadial"), bn);
   glUniform1f(INFINITE_UNIFORM_LOC(prog, "uHairShift"), m.hairShift * 0.017453293f);
}

GeometryNode::~GeometryNode()
{
   GLUtil::DestroyFbo(mPreview);
}

void GeometryNode::RebuildIfNeeded()
{
   // A patch file, OSC or RPC stores any int; the sliders bind only the UI.
   // Plane at detail 1e9 sized a 1e18-vertex grid and hung the main thread
   // (B-L-001). The ceilings sit well past every knob and saved patch.
   detail = std::clamp(detail, 1, 512);
   sides = std::clamp(sides, 3, 512);
   bevelSegments = std::clamp(bevelSegments, 1, 16);
   knotP = std::clamp(knotP, 1, 64);
   knotQ = std::clamp(knotQ, 1, 64);
   if (shape == mBuiltShape && detail == mBuiltDetail && sides == mBuiltSides &&
       knotP == mBuiltP && knotQ == mBuiltQ && tubeRadius == mBuiltTube &&
       bevel == mBuiltBevel && bevelSegments == mBuiltBevelSegments &&
       superN2 == mBuiltN2 && superN3 == mBuiltN3 && discInner == mBuiltDiscInner &&
       superP2 == mBuiltP2 && superP3 == mBuiltP3 && !mMesh.Empty())
      return;

   switch (shape)
   {
      case 0: mMesh = Primitives::Plane(detail); break;
      case 1: mMesh = Primitives::Cube(std::max(1, detail / 8)); break;
      case 2: mMesh = Primitives::Sphere(detail, sides * 2); break;
      case 3: mMesh = Primitives::Icosphere(std::max(0, std::min(4, detail / 8))); break;
      case 4: mMesh = Primitives::Torus(detail, sides, tubeRadius); break;
      case 5: mMesh = Primitives::Cylinder(sides, std::max(1, detail / 8), 1.0f); break;
      case 6: mMesh = Primitives::Cone(sides, std::max(1, detail / 8)); break;
      case 7: mMesh = Primitives::TorusKnot(detail * 8, sides, tubeRadius, knotP, knotQ); break;
      case 8: mMesh = Primitives::Capsule(detail, sides * 2, tubeRadius); break;
      case 9: mMesh = Primitives::Tube(sides, std::max(1, detail / 8), tubeRadius); break;
      case 10: mMesh = Primitives::Pyramid(sides); break;
      case 11: mMesh = Primitives::Prism(sides, std::max(1, detail / 8)); break;
      case 12: mMesh = Primitives::Helix(detail * 8, sides, tubeRadius * 0.4f,
                                         (float)knotP, (float)knotQ * 0.5f); break;
      case 13: mMesh = Primitives::Supershape(detail, sides * 2,
                                              (float)knotP, 1.0f, superN2, superN3,
                                              (float)knotQ, 1.0f, superP2, superP3); break;
      case 14: mMesh = Primitives::Tetrahedron(); break;
      case 15: mMesh = Primitives::Octahedron(); break;
      case 16: mMesh = Primitives::Dodecahedron(); break;
      case 17: mMesh = Primitives::RoundedCube(std::max(2, detail / 3), tubeRadius * 0.5f); break;
      case 18: mMesh = Primitives::MobiusStrip(detail * 4, std::max(1, detail / 6), tubeRadius); break;
      case 19: mMesh = Primitives::KleinBottle(detail * 2, detail * 2); break;
      // The extruded profiles reuse `tube` as depth and `superN2` as the shape
      // of the profile, rather than growing a parallel set of sliders.
      case 20: mMesh = Primitives::Gear(sides, tubeRadius * 0.5f, superN2 * 0.25f,
                                        superN3 * 0.2f); break;
      case 21: mMesh = Primitives::Star(sides, superN2 * 0.5f, tubeRadius * 0.5f); break;
      case 22: mMesh = Primitives::Disc(std::max(3, sides * 2), discInner * 0.5f); break;
      default: mMesh = Primitives::Arrow(sides, tubeRadius * 0.3f, superN2 * 0.35f); break;
   }

   if (!windingFix && (shape == 2 || shape == 5 || shape == 6 || shape == 7 || shape == 10 ||
                       shape == 11 || shape == 12 || shape == 13 || shape >= 23))
   {
      Primitives::FlipWinding(mMesh);
      if (shape == 11 || shape >= 23) mMesh = MeshOps::RecalculateNormals(mMesh, true, false);
      if (shape == 13) mMesh = MeshOps::RecalculateNormals(mMesh, false, false);
   }

   mBuiltShape = shape;
   mBuiltDetail = detail;
   mBuiltSides = sides;
   mBuiltP = knotP;
   mBuiltQ = knotQ;
   if (bevel > 0.0f)
      mMesh = MeshOps::Bevel(mMesh, bevel, bevelSegments);

   mBuiltTube = tubeRadius;
   mBuiltBevel = bevel;
   mBuiltBevelSegments = bevelSegments;
   mBuiltN2 = superN2; mBuiltN3 = superN3; mBuiltDiscInner = discInner;
   mBuiltP2 = superP2; mBuiltP3 = superP3;
   mMeshRevision = NextMeshRevision();
}

const Mesh& GeometryNode::GetMesh()
{
   if (bypassed)
      return kEmptyMesh;
   RebuildIfNeeded();
   return mMesh;
}

unsigned long long GeometryNode::MeshRevision()
{
   if (bypassed)
      return 0;
   RebuildIfNeeded();
   return mMeshRevision;
}

Mat4 GeometryNode::GetModelMatrix() const
{
   const float spin = spinY * (float)Transport::Instance().Beats();
   Mat4 m = Mat4::Scale(scaleX * uniformScale, scaleY * uniformScale, scaleZ * uniformScale);
   m = Mat4::Multiply(Mat4::RotationZ(rotZ), m);
   m = Mat4::Multiply(Mat4::RotationY(rotY + spin), m);
   m = Mat4::Multiply(Mat4::RotationX(rotX), m);
   m = Mat4::Multiply(Mat4::Translation(posX, posY, posZ), m);
   return m;
}

Material GeometryNode::GetMaterial() const
{
   Material m;
   m.color[0] = color[0]; m.color[1] = color[1]; m.color[2] = color[2];
   m.metallic = metallic;
   m.roughness = roughness;
   m.opacity = opacity;
   m.shading = shading;
   m.emissionColor[0] = emissionColor[0];
   m.emissionColor[1] = emissionColor[1];
   m.emissionColor[2] = emissionColor[2];
   m.emission = emission;
   m.ior = ior;
   m.transmission = transmission;
   m.transmissionRoughness = transmissionRoughness;
   m.specular = specular;
   m.clearcoat = clearcoat;
   m.clearcoatRoughness = clearcoatRoughness;
   m.subsurface = subsurface;
   m.subsurfaceColor[0] = subsurfaceColor[0];
   m.subsurfaceColor[1] = subsurfaceColor[1];
   m.subsurfaceColor[2] = subsurfaceColor[2];
   m.subsurfaceRadius = subsurfaceRadius;
   m.sheen = sheen;
   m.sheenColor[0] = sheenColor[0];
   m.sheenColor[1] = sheenColor[1];
   m.sheenColor[2] = sheenColor[2];
   m.sheenRoughness = sheenRoughness;
   m.sheenDirection = sheenDirection;
   m.iridescence = iridescence;
   m.iridescenceIor = iridescenceIor;
   m.iridescenceThickness = iridescenceThickness;
   m.anisotropy = anisotropy;
   m.anisotropyRotation = anisotropyRotation;
   m.dispersion = dispersion;
   m.alphaCutoff = alphaCutoff;
   return m;
}

unsigned long long GeometryNode::MaterialRevision() const
{
   return ComputeContentRevision(GetMaterial(), mMaterialRevision, mLastMaterialHash);
}

unsigned int GeometryNode::GetSurfaceTexture()
{
   return mTextureInput.Texture();
}

unsigned int GeometryNode::GetOutputTexture()
{
   return GLUtil::FboTexture(mPreview);
}

void GeometryNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;

   RebuildIfNeeded();
   if (mTextureInput.IsConnected())
      mTextureInput.Pull(frameId);
   // The node's own preview is drawn by the editor using a shared solo renderer;
   // geometry itself produces no image.
}

// ================================================================= Render

const std::vector<std::string>& Render3DNode::ProjectionNames() { return kProjectionNames; }
const std::vector<std::string>& Render3DNode::FisheyeLensNames() { return kFisheyeLensNames; }
const std::vector<std::string>& Render3DNode::RenderPassNames() { return kRenderPassNames; }
const std::vector<std::string>& Render3DNode::MistFalloffNames() { return kMistFalloffNames; }
const std::vector<std::string>& Render3DNode::CavityTypeNames() { return kCavityTypeNames; }
const std::vector<std::string>& Render3DNode::MotionPositionNames() { return kMotionPositionNames; }
const std::vector<std::string>& Render3DNode::ViewShadingNames() { return kViewShadingNames; }
const std::vector<std::string>& Render3DNode::SolidLightingNames() { return kSolidLightingNames; }
const std::vector<std::string>& Render3DNode::SolidColorNames() { return kSolidColorNames; }
const std::vector<std::string>& Render3DNode::MatcapNames() { return kMatcapNames; }
const std::vector<std::string>& Render3DNode::SampleNames() { return kSampleNames; }
const std::vector<std::string>& Render3DNode::TonemapNames() { return kTonemapNames; }
const std::vector<std::string>& Render3DNode::EngineNames() { return LiveEngineAvailable() ? kEngineNames : kEngineNamesGl; }
int Render3DNode::PathTraceSampleCount() const { return std::clamp(ptSamples, 1, 4096); }
const std::vector<std::string>& Render3DNode::ShadowQualityNames() { return kShadowQualityNames; }

void Render3DNode::RigLight::From(const LightNode& n)
{
   std::memcpy(color, n.color, sizeof(color));
   if (n.useTemperature)   // the black body tints the colour; both are mixed in linear light, sent as sRGB
   {
      float tint[3];
      LightNode::TemperatureColor(n.temperature, tint);
      for (int k = 0; k < 3; k++)
         color[k] = ColorSpace::LinearToSrgb(ColorSpace::SrgbToLinear(std::max(0.0f, color[k])) * tint[k]);
   }
   type = n.type;
   // Unnormalized, an area light gives out more the bigger it is (1 x 1 = as normalized).
   // A disc covers pi/4 of its width x height box.
   intensity = n.intensity * ((type == 5 && !n.normalize) ? std::max(0.01f, n.areaWidth * n.areaHeight * (n.areaShape == 1 ? 0.78539816f : 1.0f)) : 1.0f);
   intensity *= std::exp2(n.exposure);
   cutoff = n.useCutoff ? std::max(0.001f, n.cutoffDistance) : 0.0f;
   spotAngle = n.spotSquare ? -n.spotAngle : n.spotAngle;   // negative: Square
   spotPenumbra = n.spotPenumbra;
   areaW = n.areaWidth;
   areaH = n.areaHeight;
   areaShape = n.areaShape == 1 ? 1 : 0;
   areaSpread = std::clamp(n.areaSpread, 1.0f, 180.0f);
   diffuse = n.diffuse;
   specular = n.specular;
   transmission = n.transmission;
   falloff = 0.25f * std::max(0.0f, n.falloff) * (n.softFalloff ? 1.0f : -1.0f);
   castShadow = n.castShadow;
   shadowSoft = std::max(0.0f, n.shadowRadius) / 0.25f * std::max(0.0f, n.shadowFilter);
   shadowRes = n.shadowRes;
   shadowClip = n.shadowClip;
   ies = (type == 1 || type == 4) ? n.iesFile : std::string();
}
const std::vector<std::string>& Render3DNode::SpriteShapeNames() { return kSpriteShapeNames; }
const std::vector<std::string>& Render3DNode::SpriteSizeModeNames() { return kSpriteSizeModeNames; }

void Render3DNode::ReleaseShadowTargets()
{
   if (mShadowTex != 0) { Bench::GpuMem::ReleaseTexture(mShadowTex); glDeleteTextures(1, &mShadowTex); mShadowTex = 0; }
   if (mShadowFbo != 0) { glDeleteFramebuffers(1, &mShadowFbo); mShadowFbo = 0; }
   mShadowSize = 0;
}

bool Render3DNode::EnsureShadowShader()
{
   if (mShadowShaderTried)
      return mShadowProgram != 0;
   mShadowShaderTried = true;

   auto compile = [](GLenum type, const char* src) -> unsigned int {
      unsigned int shader = glCreateShader(type);
      glShaderSource(shader, 1, &src, nullptr);
      glCompileShader(shader);
      GLint ok = 0;
      glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
      if (!ok)
      {
         char log[1024];
         glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
         fprintf(stderr, "Shadow shader error: %s\n", log);
         glDeleteShader(shader);
         return 0u;
      }
      return shader;
   };

   const unsigned int vert = compile(GL_VERTEX_SHADER, kShadowVertSrc);
   const unsigned int frag = compile(GL_FRAGMENT_SHADER, kShadowFragSrc);
   if (vert == 0 || frag == 0)
      return false;

   mShadowProgram = glCreateProgram();
   // Same attribute slots as the main program, so one VAO serves both passes.
   glBindAttribLocation(mShadowProgram, 0, "aPos");
   glBindAttribLocation(mShadowProgram, 3, "aInstance");
   glAttachShader(mShadowProgram, vert);
   glAttachShader(mShadowProgram, frag);
   glLinkProgram(mShadowProgram);
   GLUtil::ForgetUniformLocations();
   glDeleteShader(vert);
   glDeleteShader(frag);

   GLint linked = 0;
   glGetProgramiv(mShadowProgram, GL_LINK_STATUS, &linked);
   if (!linked)
   {
      char log[1024];
      glGetProgramInfoLog(mShadowProgram, sizeof(log), nullptr, log);
      fprintf(stderr, "Shadow link error: %s\n", log);
      glDeleteProgram(mShadowProgram);
      mShadowProgram = 0;
      return false;
   }
   return true;
}

bool Render3DNode::EnsureShadowResources(int size)
{
   if (mShadowFbo != 0 && mShadowSize == size)
      return true;
   ReleaseShadowTargets();

   glGenTextures(1, &mShadowTex);
   glBindTexture(GL_TEXTURE_2D, mShadowTex);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   // Clamped to a border of 1.0 (fully lit) so geometry outside the shadow
   // volume is not shadowed by the edge texel repeating.
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
   const float border[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
   glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
   // Hardware depth comparison, which is what makes each PCF tap a single
   // instruction instead of a fetch and a branch.
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
   Bench::GpuMem::RecordTexture(mShadowTex, Bench::GpuMemCategory::ShadowMaps, size, size, GL_DEPTH_COMPONENT24, false, "Render3D_Shadow");

   glGenFramebuffers(1, &mShadowFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mShadowFbo);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, mShadowTex, 0);
   // Depth only: no colour attachment at all.
   glDrawBuffer(GL_NONE);
   glReadBuffer(GL_NONE);

   const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
   glBindFramebuffer(GL_FRAMEBUFFER, 0);
   glBindTexture(GL_TEXTURE_2D, 0);
   if (status != GL_FRAMEBUFFER_COMPLETE)
   {
      fprintf(stderr, "Shadow framebuffer incomplete: 0x%x\n", status);
      ReleaseShadowTargets();
      return false;
   }

   mShadowSize = size;
   return true;
}

bool Render3DNode::EnsureEnvBgShader()
{
   if (mEnvBgShaderTried)
      return mEnvBgProgram != 0;
   mEnvBgShaderTried = true;

   auto compile = [](GLenum type, const char* src) -> unsigned int {
      unsigned int shader = glCreateShader(type);
      glShaderSource(shader, 1, &src, nullptr);
      glCompileShader(shader);
      GLint ok = 0;
      glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
      if (!ok)
      {
         char log[1024];
         glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
         fprintf(stderr, "Render3D env background shader error: %s\n", log);
         glDeleteShader(shader);
         return 0u;
      }
      return shader;
   };

   const unsigned int vert = compile(GL_VERTEX_SHADER, kEnvBgVertSrc);
   const unsigned int frag = compile(GL_FRAGMENT_SHADER, kEnvBgFragSrc);
   if (vert == 0 || frag == 0)
      return false;

   mEnvBgProgram = glCreateProgram();
   glAttachShader(mEnvBgProgram, vert);
   glAttachShader(mEnvBgProgram, frag);
   glLinkProgram(mEnvBgProgram);
   GLUtil::ForgetUniformLocations();
   glDeleteShader(vert);
   glDeleteShader(frag);

   GLint linked = 0;
   glGetProgramiv(mEnvBgProgram, GL_LINK_STATUS, &linked);
   if (!linked)
   {
      char log[1024];
      glGetProgramInfoLog(mEnvBgProgram, sizeof(log), nullptr, log);
      fprintf(stderr, "Render3D env background link error: %s\n", log);
      glDeleteProgram(mEnvBgProgram);
      mEnvBgProgram = 0;
      return false;
   }
   return true;
}

// GetGpuPoints() first: a GPU point producer builds its CPU cloud only when
// someone asks for it, and a presence test must not be that someone.
static bool IsCloudSource(IGeometrySource* s)
{
   return s->GetGpuPoints() != nullptr || s->GetPointCloud() != nullptr;
}

bool Render3DNode::SourceBounds(const IGeometrySource* source, float outLo[3], float outHi[3]) const
{
   for (int i = 0; i < (int)mDraw.size() && i < (int)mGpu.size(); i++)
   {
      if (mDraw[i] != source || !mGpu[i].hasBounds)
         continue;
      const Mat4 model = IsCloudSource(mDraw[i]) ? Mat4::Identity() : mDraw[i]->GetModelMatrix();
      for (int k = 0; k < 3; k++) { outLo[k] = 1e30f; outHi[k] = -1e30f; }
      for (int corner = 0; corner < 8; corner++)
      {
         const float c[3] = {
            (corner & 1) ? mGpu[i].hi[0] : mGpu[i].lo[0],
            (corner & 2) ? mGpu[i].hi[1] : mGpu[i].lo[1],
            (corner & 4) ? mGpu[i].hi[2] : mGpu[i].lo[2]
         };
         for (int k = 0; k < 3; k++)
         {
            const float w = model.m[k] * c[0] + model.m[4 + k] * c[1] +
                            model.m[8 + k] * c[2] + model.m[12 + k];
            outLo[k] = std::min(outLo[k], w);
            outHi[k] = std::max(outHi[k], w);
         }
      }
      return true;
   }
   return false;
}

bool Render3DNode::SceneBounds(float outLo[3], float outHi[3])
{
   outLo[0] = outLo[1] = outLo[2] = 1e30f;
   outHi[0] = outHi[1] = outHi[2] = -1e30f;
   bool any = false;

   for (int i = 0; i < (int)mDraw.size(); i++)
   {
      if (i >= (int)mGpu.size() || !mGpu[i].hasBounds)
         continue;
      if (mDraw[i] == nullptr)
         continue;
      // A cloud slot's bounds are already world-space (drawCloudSlot bakes
      // its source's model matrix into every particle position before ever
      // touching mGpu[i].lo/hi), so pushing them through mDraw[i]'s model
      // matrix here too would double-transform them.
      const bool isCloud = IsCloudSource(mDraw[i]);
      const Mat4 model = isCloud ? Mat4::Identity() : mDraw[i]->GetModelMatrix();
      // The eight corners through the matrix: a rotated box's true extent
      // cannot be had from transforming the min and max alone.
      for (int corner = 0; corner < 8; corner++)
      {
         const float c[3] = {
            (corner & 1) ? mGpu[i].hi[0] : mGpu[i].lo[0],
            (corner & 2) ? mGpu[i].hi[1] : mGpu[i].lo[1],
            (corner & 4) ? mGpu[i].hi[2] : mGpu[i].lo[2]
         };
         for (int k = 0; k < 3; k++)
         {
            const float w = model.m[k] * c[0] + model.m[4 + k] * c[1] +
                            model.m[8 + k] * c[2] + model.m[12 + k];
            outLo[k] = std::min(outLo[k], w);
            outHi[k] = std::max(outHi[k], w);
         }
      }
      any = true;
   }
   return any;
}

void Render3DNode::ReleaseTargets()
{
   if (mSceneColorTex != 0) { Bench::GpuMem::ReleaseTexture(mSceneColorTex); glDeleteTextures(1, &mSceneColorTex); mSceneColorTex = 0; }
   if (mSceneColorFbo != 0) { glDeleteFramebuffers(1, &mSceneColorFbo); mSceneColorFbo = 0; }
   if (mColorTex != 0) { Bench::GpuMem::ReleaseTexture(mColorTex); glDeleteTextures(1, &mColorTex); mColorTex = 0; }
   if (mDepthTex != 0) { Bench::GpuMem::ReleaseTexture(mDepthTex); glDeleteTextures(1, &mDepthTex); mDepthTex = 0; }
   if (mFbo != 0) { glDeleteFramebuffers(1, &mFbo); mFbo = 0; }
   if (mMsColor != 0) { Bench::GpuMem::ReleaseRenderbuffer(mMsColor); glDeleteRenderbuffers(1, &mMsColor); mMsColor = 0; }
   if (mMsDepth != 0) { Bench::GpuMem::ReleaseRenderbuffer(mMsDepth); glDeleteRenderbuffers(1, &mMsDepth); mMsDepth = 0; }
   if (mMsFbo != 0) { glDeleteFramebuffers(1, &mMsFbo); mMsFbo = 0; }
}

Render3DNode::~Render3DNode()
{
   ReleaseTargets();
   ReleasePost();
   ReleaseHdr();
   ReleaseFinish();
   ReleasePano();
   ReleasePathTrace();
   ReleaseProbes();
   ReleaseEngine();
   ReleaseShadowTargets();
   for (GLUtil::Fbo& f : mPassFbo)
      GLUtil::DestroyFbo(f);
   void ReleaseRender3DMrt(const Render3DNode* node);
   ReleaseRender3DMrt(this);
   for (GpuMesh& gpu : mGpu)
      ReleaseGpuMesh(gpu);
   if (mProgramFull != 0) glDeleteProgram(mProgramFull);
   if (mProgramOpaque != 0) glDeleteProgram(mProgramOpaque);
   if (mShadowProgram != 0) glDeleteProgram(mShadowProgram);
   if (mEnvBgProgram != 0) glDeleteProgram(mEnvBgProgram);
   if (mEnvBgVao != 0) glDeleteVertexArrays(1, &mEnvBgVao);
}

void Render3DNode::ReleaseGpuMesh(GpuMesh& gpu)
{
   if (gpu.vbo != 0) { Bench::GpuMem::ReleaseBuffer(gpu.vbo); glDeleteBuffers(1, &gpu.vbo); gpu.vbo = 0; }
   if (gpu.ibo != 0) { Bench::GpuMem::ReleaseBuffer(gpu.ibo); glDeleteBuffers(1, &gpu.ibo); gpu.ibo = 0; }
   if (gpu.instanceVbo != 0) { Bench::GpuMem::ReleaseBuffer(gpu.instanceVbo); glDeleteBuffers(1, &gpu.instanceVbo); gpu.instanceVbo = 0; }
   if (gpu.instanceColorVbo != 0) { Bench::GpuMem::ReleaseBuffer(gpu.instanceColorVbo); glDeleteBuffers(1, &gpu.instanceColorVbo); gpu.instanceColorVbo = 0; }
   if (gpu.vertexColorVbo != 0) { Bench::GpuMem::ReleaseBuffer(gpu.vertexColorVbo); glDeleteBuffers(1, &gpu.vertexColorVbo); gpu.vertexColorVbo = 0; }
   if (gpu.wearVbo != 0) { Bench::GpuMem::ReleaseBuffer(gpu.wearVbo); glDeleteBuffers(1, &gpu.wearVbo); gpu.wearVbo = 0; }
   if (gpu.vao != 0) { glDeleteVertexArrays(1, &gpu.vao); gpu.vao = 0; }
   gpu = GpuMesh();
}

// GPUPOINTSTEST renders the same scene with and without the opaque variant
// and requires the same pixels.
// INFINITE_RENDER3D_OPAQUE_VARIANT=0 draws everything with the full program
// (B11 A/B of step 5 in one binary).
static bool sOpaqueVariantEnabled = []
{
   const char* v = getenv("INFINITE_RENDER3D_OPAQUE_VARIANT");
   return v == nullptr || v[0] != '0';
}();
void Render3DSetOpaqueVariantForTest(bool enabled) { sOpaqueVariantEnabled = enabled; }
// Draws that went through the opaque variant, so the test can tell "same
// pixels" from "the variant never ran".
static int sOpaqueVariantDraws = 0;
int Render3DOpaqueVariantDrawsForTest() { return sOpaqueVariantDraws; }
static int sGpuInstanceDraws = 0;
int Render3DGpuInstanceDrawsForTest() { return sGpuInstanceDraws; }

// GPU points step 6: ResolveGpuInstances, unless the blended draw needs its
// copies sorted back to front (a CPU job). nullptr = upload InstanceTransforms().
static const GpuPoints* GpuInstancesFor(IGeometrySource* source, InstanceOnPointsNode* instancer,
                                        const Material& material)
{
   if ((material.opacity < 0.999f || material.textureAlpha || material.opacityMapped) && material.transmission <= 0.001f)
      return nullptr;
   return ResolveGpuInstances(source, instancer);
}

// Points `program` at the GPU instances: textures on units 11/12 (as the
// sprite path), the point matrix, the size factor, the wrapping group matrix
// and the stamp's own model.
static void BindGpuInstances(unsigned int program, const GpuPoints& gp, InstanceOnPointsNode& instancer,
                             const Mat4& groupMatrix)
{
   glActiveTexture(GL_TEXTURE11);
   glBindTexture(GL_TEXTURE_2D, gp.posTex);
   glActiveTexture(GL_TEXTURE12);
   glBindTexture(GL_TEXTURE_2D, gp.colorTex);
   glActiveTexture(GL_TEXTURE0);
   glUniform1i(INFINITE_UNIFORM_LOC(program, "uPointPos"), 11);
   glUniform1i(INFINITE_UNIFORM_LOC(program, "uPointColor"), 12);
   glUniform1i(INFINITE_UNIFORM_LOC(program, "uPointTexW"), gp.texW);
   glUniformMatrix4fv(INFINITE_UNIFORM_LOC(program, "uPointModel"), 1, GL_FALSE, gp.pointMatrix.m);
   glUniform1f(INFINITE_UNIFORM_LOC(program, "uPointSizeScale"), instancer.GpuInstanceSizeScale());
   glUniformMatrix4fv(INFINITE_UNIFORM_LOC(program, "uInstanceGroup"), 1, GL_FALSE, groupMatrix.m);
   const Mat4 shape = instancer.GpuInstanceShapeModel();
   glUniformMatrix4fv(INFINITE_UNIFORM_LOC(program, "uShapeModel"), 1, GL_FALSE, shape.m);
}

bool Render3DNode::EnsureShader()
{
   if (mShaderTried)
      return mProgram != 0;
   mShaderTried = true;

   auto compile = [](GLenum type, const char* src) -> unsigned int {
      unsigned int shader = glCreateShader(type);
      glShaderSource(shader, 1, &src, nullptr);
      glCompileShader(shader);
      GLint ok = 0;
      glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
      if (!ok)
      {
         char log[1024];
         glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
         fprintf(stderr, "Render3D shader error: %s\n", log);
         glDeleteShader(shader);
         return 0u;
      }
      return shader;
   };

   auto link = [](unsigned int vert, unsigned int frag) -> unsigned int {
      unsigned int program = glCreateProgram();
      glBindAttribLocation(program, 0, "aPos");
      glBindAttribLocation(program, 1, "aNormal");
      glBindAttribLocation(program, 2, "aUv");
      glBindAttribLocation(program, 3, "aInstance"); // occupies locations 3..6
      glBindAttribLocation(program, 7, "aInstanceColor");
      glBindAttribLocation(program, 8, "aVertexColor");
      glBindAttribLocation(program, 9, "aWear");
      glAttachShader(program, vert);
      glAttachShader(program, frag);
      glLinkProgram(program);
      GLUtil::ForgetUniformLocations();

      GLint linked = 0;
      glGetProgramiv(program, GL_LINK_STATUS, &linked);
      if (!linked)
      {
         char log[1024];
         glGetProgramInfoLog(program, sizeof(log), nullptr, log);
         fprintf(stderr, "Render3D link error: %s\n", log);
         glDeleteProgram(program);
         return 0u;
      }
      return program;
   };

   const unsigned int vert = compile(GL_VERTEX_SHADER, kVertSrc);
   std::string fragSrc = R3dAbGlsl(kFragSrc); // with the active A/B switches (Render3DAb.h)
   FitTextureUnits(fragSrc);
   if (!mFldGlsl.empty())
   {
      const size_t at = fragSrc.find("//@FLD_MAT_LIB@");
      if (at != std::string::npos) fragSrc.insert(at, mFldGlsl);
   }
   const unsigned int frag = compile(GL_FRAGMENT_SHADER, fragSrc.c_str());
   // The same source with INF_NO_DISCARD defined after the #version line.
   std::string opaqueSrc = fragSrc;
   opaqueSrc.insert(opaqueSrc.find('\n') + 1, "#define INF_NO_DISCARD\n");
   const unsigned int opaqueFrag = compile(GL_FRAGMENT_SHADER, opaqueSrc.c_str());
   if (vert != 0 && frag != 0)
   {
      mProgramFull = link(vert, frag);
      // Optional: without it every draw uses the full program, as before.
      if (opaqueFrag != 0)
         mProgramOpaque = link(vert, opaqueFrag);
   }
   if (vert != 0) glDeleteShader(vert);
   if (frag != 0) glDeleteShader(frag);
   if (opaqueFrag != 0) glDeleteShader(opaqueFrag);
   mProgram = mProgramFull;
   return mProgram != 0;
}

bool Render3DNode::EnsureResources(int w, int h, int sampleCount)
{
   // HDR needs the float target to hold light above 1.0 until the tonemap at the end.
   const bool wantFloat = floatOutput || HdrActive() || mPassKeepFloat || FinishActive();
   if (mFbo != 0 && mWidth == w && mHeight == h && mActiveSamples == sampleCount && mFloatTarget == wantFloat)
      return true;

   ReleaseTargets();
   mFloatTarget = wantFloat;
   const GLenum colorFmt = mFloatTarget ? GL_RGBA16F : GL_RGBA8;
   const GLenum colorType = mFloatTarget ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;

   glGenTextures(1, &mColorTex);
   glBindTexture(GL_TEXTURE_2D, mColorTex);
   glTexImage2D(GL_TEXTURE_2D, 0, colorFmt, w, h, 0, GL_RGBA, colorType, nullptr);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   Bench::GpuMem::RecordTexture(mColorTex, Bench::GpuMemCategory::RenderTargets, w, h, colorFmt, false, "Render3D");

   // Depth is the piece the 2D pipeline never needed: without it triangles
   // composite in draw order instead of by distance. It is a texture rather
   // than a renderbuffer so ambient occlusion and depth of field can read it.
   glGenTextures(1, &mDepthTex);
   glBindTexture(GL_TEXTURE_2D, mDepthTex);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   Bench::GpuMem::RecordTexture(mDepthTex, Bench::GpuMemCategory::RenderTargets, w, h, GL_DEPTH_COMPONENT24, false, "Render3D_Depth");

   glGenFramebuffers(1, &mFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mFbo);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mColorTex, 0);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, mDepthTex, 0);

   GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
   glBindFramebuffer(GL_FRAMEBUFFER, 0);
   glBindTexture(GL_TEXTURE_2D, 0);
   glBindRenderbuffer(GL_RENDERBUFFER, 0);

   if (status != GL_FRAMEBUFFER_COMPLETE)
   {
      fprintf(stderr, "Render3D framebuffer incomplete: 0x%x\n", status);
      return false;
   }

   // Multisampled twin of the above. The scene is drawn here and then resolved
   // into mColorTex, which is what GetOutputTexture() hands downstream - so the
   // 2D graph is unaware any of this happened.
   int resolved = 0;
   if (sampleCount > 1)
   {
      GLint maxSamples = 0;
      glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
      resolved = std::min(sampleCount, (int)maxSamples);

      // Multisampled storage is colour + depth at every sample, so it grows with
      // both area and sample count: 4096 square at 8x is over a gigabyte of
      // renderbuffer. Halve the sample count until it fits a budget rather than
      // letting a big export try to allocate more than the GPU will give.
      const double bytesPerSample = (double)w * (double)h * 8.0;
      const double budget = 512.0 * 1024.0 * 1024.0;
      while (resolved > 1 && bytesPerSample * resolved > budget)
         resolved /= 2;
      if (resolved < 2)
         resolved = 0;
   }

   if (resolved > 1)
   {
      glGenRenderbuffers(1, &mMsColor);
      glBindRenderbuffer(GL_RENDERBUFFER, mMsColor);
      glRenderbufferStorageMultisample(GL_RENDERBUFFER, resolved, colorFmt, w, h);
      Bench::GpuMem::RecordRenderbuffer(mMsColor, Bench::GpuMemCategory::RenderTargets, w, h, colorFmt, resolved, "Render3D_MSAA");

      glGenRenderbuffers(1, &mMsDepth);
      glBindRenderbuffer(GL_RENDERBUFFER, mMsDepth);
      glRenderbufferStorageMultisample(GL_RENDERBUFFER, resolved, GL_DEPTH_COMPONENT24, w, h);
      Bench::GpuMem::RecordRenderbuffer(mMsDepth, Bench::GpuMemCategory::RenderTargets, w, h, GL_DEPTH_COMPONENT24, resolved, "Render3D_MSAA");

      glGenFramebuffers(1, &mMsFbo);
      glBindFramebuffer(GL_FRAMEBUFFER, mMsFbo);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, mMsColor);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, mMsDepth);

      status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glBindRenderbuffer(GL_RENDERBUFFER, 0);

      if (status != GL_FRAMEBUFFER_COMPLETE)
      {
         // Fall back to drawing straight into the resolve target rather than
         // failing the whole render: aliased output beats no output.
         fprintf(stderr, "Render3D multisample framebuffer incomplete: 0x%x, falling back\n", status);
         if (mMsColor != 0) { Bench::GpuMem::ReleaseRenderbuffer(mMsColor); glDeleteRenderbuffers(1, &mMsColor); mMsColor = 0; }
         if (mMsDepth != 0) { Bench::GpuMem::ReleaseRenderbuffer(mMsDepth); glDeleteRenderbuffers(1, &mMsDepth); mMsDepth = 0; }
         if (mMsFbo != 0) { glDeleteFramebuffers(1, &mMsFbo); mMsFbo = 0; }
         resolved = 0;
      }
   }

   mActiveSamples = resolved;
   mWidth = w;
   mHeight = h;

   // Mipmapped snapshot target for screen-space transmission. Plain colour
   // attachment, no depth: it only exists to be blitted into and sampled.
   glGenTextures(1, &mSceneColorTex);
   glBindTexture(GL_TEXTURE_2D, mSceneColorTex);
   glTexImage2D(GL_TEXTURE_2D, 0, colorFmt, w, h, 0, GL_RGBA, colorType, nullptr);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glGenerateMipmap(GL_TEXTURE_2D);
   Bench::GpuMem::RecordTexture(mSceneColorTex, Bench::GpuMemCategory::RenderTargets, w, h, colorFmt, true, "Render3D_SceneColor");

   glGenFramebuffers(1, &mSceneColorFbo);
   glBindFramebuffer(GL_FRAMEBUFFER, mSceneColorFbo);
   glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mSceneColorTex, 0);
   glBindFramebuffer(GL_FRAMEBUFFER, 0);
   glBindTexture(GL_TEXTURE_2D, 0);

   mSceneMaxLod = std::floor(std::log2((float)std::max(w, h)));
   return true;
}

namespace
{
   // Depth-first expansion of Group 3D containers into the sources they hold.
   // Bounded twice over - the count cap and the depth cap - so a cycle (a group
   // somehow patched into itself) cannot spin.
   void FlattenGeometry(IGeometrySource* source, int depth, int maxCount,
                        std::vector<IGeometrySource*>& out)
   {
      if (source == nullptr || (int)out.size() >= maxCount)
         return;
      const int children = source->GroupChildCount();
      if (children > 0)
      {
         // Past the depth cap the group is dropped, not drawn: its own mesh is a bake of the same children.
         if (depth < 8)
            for (int i = 0; i < children; i++)
               FlattenGeometry(source->GroupChild(i), depth + 1, maxCount, out);
         return;
      }
      out.push_back(source);
   }
}

void Render3DNode::CookContainers(int frameId)
{
   for (IGeometrySource* g : geometry)
      if (g != nullptr && g->GroupChildCount() > 0)
         if (auto* node = dynamic_cast<INode*>(g))
            node->CookIfNeeded(frameId);
   const CameraNode* lens = rig != nullptr && rig->lens != nullptr ? rig->lens : camera;
   if (lens != nullptr && lens->fit > 0)
      if (auto* node = dynamic_cast<INode*>(lens->fitTarget))
         node->CookIfNeeded(frameId);
}

std::vector<IGeometrySource*> Render3DNode::FlattenedGeometry() const
{
   std::vector<IGeometrySource*> out;
   for (int i = 0; i < kSlots; i++)
      FlattenGeometry(geometry[i], 0, kMaxDraw, out);
   return out;
}

const std::vector<IGeometrySource*>& Render3DNode::CollectDraw()
{
   mDraw = FlattenedGeometry();
   // GPU buffers follow the draw list; a shrunk list gives its tail back.
   for (size_t i = mDraw.size(); i < mGpu.size(); i++)
      ReleaseGpuMesh(mGpu[i]);
   mGpu.resize(mDraw.size());
   return mDraw;
}

void Render3DNode::ResolveCamera(float aspect, float eye[3], Mat4& view, Mat4& proj)
{
   const CameraNode* lens = camera;
   if (camera != nullptr)
   {
      camera->ComputeEye(eye);
      view = camera->ViewMatrix();
      proj = camera->ProjectionMatrix(aspect);
   }
   else
   {
      const float camAzimuthRad = camAzimuth * (float)M_PI / 180.0f;
      const float camElevationRad = camElevation * (float)M_PI / 180.0f;
      const float ce = std::cos(camElevationRad);
      eye[0] = targetX + camDistance * ce * std::cos(camAzimuthRad);
      eye[1] = targetY + camDistance * std::sin(camElevationRad);
      eye[2] = targetZ + camDistance * ce * std::sin(camAzimuthRad);
      const float target[3] = { targetX, targetY, targetZ };
      const float up[3] = { 0.0f, 1.0f, 0.0f };
      view = Mat4::LookAt(eye, target, up);
      proj = (projection == 1)
         ? Mat4::Orthographic(orthoHeight, aspect, nearPlane, farPlane)
         : Mat4::Perspective(fov * 3.14159265f / 180.0f, aspect, nearPlane, farPlane);
   }
   if (rig != nullptr && rig->hasView)
   {
      lens = rig->hasProj ? nullptr : rig->lens;
      view = rig->view;
      eye[0] = rig->eye[0]; eye[1] = rig->eye[1]; eye[2] = rig->eye[2];
      if (rig->hasProj)
         proj = rig->proj;
      else if (rig->lens != nullptr)
         proj = rig->lens->ProjectionMatrix(aspect);
   }
   if (lens == nullptr || lens->fit <= 0)
      return;
   std::vector<float> points;
   FitPoints(*lens, points);
   CameraFit::Want want;
   want.zoom = lens->fit == 2;
   want.x = lens->fitX; want.y = lens->fitY; want.fill = lens->fitFill;
   CameraFit::Solve(points, want, eye, view, proj);
}

std::vector<IGeometrySource*> Render3DNode::DrawnFrom(IGeometrySource* target, const std::string& part) const
{
   // What is drawn, where it is drawn: the pin's object is found again in the draw list, by looking back through each
   // drawn source to what feeds it, so a Transform or the 3D View's placing after it counts.
   std::vector<IGeometrySource*> drawn = FlattenedGeometry();
   auto partFits = [&](IGeometrySource* s)
   {
      return part.empty() || (s->PartName() != nullptr && ModelParts::NameFits(part, s->PartName()));
   };
   std::vector<IGeometrySource*> use;
   if (target == nullptr)
      use = drawn;
   else
   {
      std::vector<IGeometrySource*> leaves;
      FlattenGeometry(target, 0, kMaxDraw, leaves);
      for (IGeometrySource* s : drawn)
      {
         bool from = false;
         int depth = 0;
         for (IGeometrySource* up = s; up != nullptr && !from && depth < 64; up = up->PassthroughSource(), depth++)
            from = up == target || std::find(leaves.begin(), leaves.end(), up) != leaves.end();
         if (from)
            use.push_back(s);
      }
      if (use.empty())
         use = leaves; // not drawn: an unseen stand-in to aim at
   }
   use.erase(std::remove_if(use.begin(), use.end(), [&](IGeometrySource* s) { return !partFits(s); }), use.end());
   return use;
}

bool Render3DNode::PointOnScreen(const ScreenAsk& ask, ScreenAnswer& out)
{
   out = ScreenAnswer();
   const std::vector<IGeometrySource*> use = DrawnFrom(ask.target, ask.part);
   // The middle of the target's box in its own axes, so the offset turns with it. Several pieces: the box round them
   // all, in the first one's axes.
   float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
   Mat4 frame;
   if (!use.empty())
      frame = use[0]->GetModelMatrix();
   const Mat4 back = Mat4::Inverse(frame);
   for (IGeometrySource* s : use)
   {
      const Mat4 to = Mat4::Multiply(back, s->GetModelMatrix());
      auto take = [&](const float* p)
      {
         for (int k = 0; k < 3; k++)
         {
            const float v = to.m[k] * p[0] + to.m[4 + k] * p[1] + to.m[8 + k] * p[2] + to.m[12 + k];
            lo[k] = std::min(lo[k], v);
            hi[k] = std::max(hi[k], v);
         }
      };
      if (const std::vector<Particle>* cloud = s->GetPointCloud(); cloud != nullptr && !cloud->empty())
         for (const Particle& p : *cloud) take(&p.px);
      else
         for (const Vertex& v : s->GetMesh().vertices) take(&v.px);
   }
   float local[3];
   for (int k = 0; k < 3; k++)
      local[k] = (lo[k] <= hi[k] ? (lo[k] + hi[k]) * 0.5f : 0.0f) + ask.offset[k];
   float at[3];
   for (int k = 0; k < 3; k++)
      at[k] = frame.m[k] * local[0] + frame.m[4 + k] * local[1] + frame.m[8 + k] * local[2] + frame.m[12 + k];

   float eye[3];
   Mat4 view, proj;
   ResolveCamera(std::max(1.0f, width) / std::max(1.0f, height), eye, view, proj);
   const Mat4 vp = Mat4::Multiply(proj, view);
   float clip[4];
   for (int k = 0; k < 4; k++)
      clip[k] = vp.m[k] * at[0] + vp.m[4 + k] * at[1] + vp.m[8 + k] * at[2] + vp.m[12 + k];
   const float depth = -(view.m[2] * at[0] + view.m[6] * at[1] + view.m[10] * at[2] + view.m[14]);
   out.depth = depth;
   if (depth <= 0.0f || clip[3] <= 1e-6f)
      return false; // behind the camera
   out.x = clip[0] / clip[3] * 0.5f + 0.5f;
   out.y = 0.5f - clip[1] / clip[3] * 0.5f;
   if (out.x < 0.0f || out.x > 1.0f || out.y < 0.0f || out.y > 1.0f)
      return true;
   out.visible = true;
   if (!ask.hide)
      return true;

   // A straight line from the lens to the point, against everything drawn. An orthographic camera looks along its axis.
   float from[3], dir[3], len = 0.0f;
   const bool flat = proj.m[15] != 0.0f;
   for (int k = 0; k < 3; k++)
      from[k] = flat ? at[k] + view.m[k * 4 + 2] * depth : eye[k];
   for (int k = 0; k < 3; k++)
   {
      dir[k] = at[k] - from[k];
      len += dir[k] * dir[k];
   }
   len = std::sqrt(len);
   if (len <= 1e-6f)
      return true;
   // A point on a surface must not be hidden by that surface: stop a little short of it.
   const float stop = 1.0f - std::min(0.5f, std::max(0.0f, ask.slack) / len);
   for (IGeometrySource* s : FlattenedGeometry())
   {
      if (s->GetPointCloud() != nullptr && !s->GetPointCloud()->empty())
         continue; // dust and sparks hide nothing
      if (!ask.selfHides && std::find(use.begin(), use.end(), s) != use.end())
         continue;
      if (s->GetMaterial().opacity < 0.5f || s->GetMaterial().transmission > 0.5f)
         continue; // seen through
      const Mesh& m = s->GetMesh();
      if (m.vertices.empty())
         continue;
      ScreenBox& box = mScreenBoxes[s];
      if (box.revision != s->MeshRevision())
      {
         box.revision = s->MeshRevision();
         for (int k = 0; k < 3; k++) { box.lo[k] = 1e30f; box.hi[k] = -1e30f; }
         for (const Vertex& v : m.vertices)
            for (int k = 0; k < 3; k++)
            {
               box.lo[k] = std::min(box.lo[k], (&v.px)[k]);
               box.hi[k] = std::max(box.hi[k], (&v.px)[k]);
            }
      }
      auto hits = [&](const Mat4& place)
      {
         const Mat4 inv = Mat4::Inverse(place);
         float o[3], d[3], t0 = 0.0f, t1 = stop;
         for (int k = 0; k < 3; k++)
         {
            o[k] = inv.m[k] * from[0] + inv.m[4 + k] * from[1] + inv.m[8 + k] * from[2] + inv.m[12 + k];
            d[k] = inv.m[k] * dir[0] + inv.m[4 + k] * dir[1] + inv.m[8 + k] * dir[2];
            if (std::fabs(d[k]) < 1e-20f)
            {
               if (o[k] < box.lo[k] || o[k] > box.hi[k])
                  return false;
               continue;
            }
            const float a = (box.lo[k] - o[k]) / d[k], b = (box.hi[k] - o[k]) / d[k];
            t0 = std::max(t0, std::min(a, b));
            t1 = std::min(t1, std::max(a, b));
         }
         if (t0 > t1)
            return false;
         for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
         {
            const float* a = &m.vertices[m.indices[i]].px;
            const float* b = &m.vertices[m.indices[i + 1]].px;
            const float* c = &m.vertices[m.indices[i + 2]].px;
            const float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            const float p[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
            const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (det == 0.0f)
               continue;
            const float s0[3] = { o[0] - a[0], o[1] - a[1], o[2] - a[2] };
            const float u = (s0[0] * p[0] + s0[1] * p[1] + s0[2] * p[2]) / det;
            if (!(u >= 0.0f && u <= 1.0f))
               continue;
            const float q[3] = { s0[1] * e1[2] - s0[2] * e1[1], s0[2] * e1[0] - s0[0] * e1[2], s0[0] * e1[1] - s0[1] * e1[0] };
            const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
            if (!(v >= 0.0f && u + v <= 1.0f))
               continue;
            const float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (t > 1e-4f && t < stop)
               return true;
         }
         return false;
      };
      if (InstanceOnPointsNode* instancer = FindInstancer(s))
      {
         const std::vector<Mat4>& copies = ResolveInstanceTransforms(s, instancer);
         const std::vector<unsigned char>* picked = ResolveInstanceSelection(s);
         const Mat4 group = s->GetInstanceGroupMatrix();
         for (size_t i = 0; i < copies.size() && out.visible; i++)
            if ((picked == nullptr || picked->size() != copies.size() || (*picked)[i] != 0) && hits(Mat4::Multiply(group, copies[i])))
               out.visible = false;
      }
      else if (hits(s->GetModelMatrix()))
         out.visible = false;
      if (!out.visible)
         return true;
   }
   return true;
}

void Render3DNode::FitPoints(const CameraNode& lens, std::vector<float>& out)
{
   const std::vector<IGeometrySource*> use = DrawnFrom(lens.fitTarget, lens.fitPart);
   for (auto& kept : mFitOutlines)
      kept.second.seen = false;
   std::vector<float> world;
   auto place = [&](const std::vector<float>& p, const Mat4& m)
   {
      for (size_t i = 0; i + 2 < p.size(); i += 3)
         for (int k = 0; k < 3; k++)
            world.push_back(m.m[k] * p[i] + m.m[4 + k] * p[i + 1] + m.m[8 + k] * p[i + 2] + m.m[12 + k]);
   };
   for (IGeometrySource* s : use)
   {
      const std::vector<Particle>* cloud = s->GetPointCloud();
      const bool dots = cloud != nullptr && !cloud->empty();
      const unsigned long long revision = dots ? s->PointCloudRevision() : s->MeshRevision();
      FitOutline& o = mFitOutlines[s];
      o.seen = true;
      if (o.points.empty() || o.revision != revision)
      {
         o.revision = revision;
         o.points.clear();
         if (dots)
            CameraFit::Outline(&(*cloud)[0].px, cloud->size(), sizeof(Particle) / sizeof(float), o.points);
         else if (const Mesh& m = s->GetMesh(); !m.vertices.empty())
            CameraFit::Outline(&m.vertices[0].px, m.vertices.size(), sizeof(Vertex) / sizeof(float), o.points);
      }
      InstanceOnPointsNode* instancer = FindInstancer(s);
      if (instancer == nullptr)
      {
         place(o.points, s->GetModelMatrix());
         continue;
      }
      const std::vector<Mat4>& copies = ResolveInstanceTransforms(s, instancer);
      const std::vector<unsigned char>* picked = ResolveInstanceSelection(s);
      const Mat4 group = s->GetInstanceGroupMatrix();
      for (size_t i = 0; i < copies.size(); i++)
         if (picked == nullptr || picked->size() != copies.size() || (*picked)[i] != 0)
            place(o.points, Mat4::Multiply(group, copies[i]));
   }
   for (auto it = mFitOutlines.begin(); it != mFitOutlines.end();)
      it = it->second.seen ? std::next(it) : mFitOutlines.erase(it);

   CameraFit::Outline(world.data(), world.size() / 3, 3, out);
   if (lens.fitSteady && !out.empty())
   {
      float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f }, c[3], r = 0.0f;
      for (size_t i = 0; i < out.size(); i++) { lo[i % 3] = std::min(lo[i % 3], out[i]); hi[i % 3] = std::max(hi[i % 3], out[i]); }
      for (int k = 0; k < 3; k++) c[k] = (lo[k] + hi[k]) * 0.5f;
      for (size_t i = 0; i + 2 < out.size(); i += 3)
         r = std::max(r, std::hypot(out[i] - c[0], out[i + 1] - c[1], out[i + 2] - c[2]));
      out.clear();
      for (int i = 0; i < 400; i++)
      {
         const float z = 1.0f - (i + 0.5f) / 200.0f, s = std::sqrt(std::max(0.0f, 1.0f - z * z)), a = 2.39996323f * (float)i;
         out.insert(out.end(), { c[0] + r * s * std::cos(a), c[1] + r * s * std::sin(a), c[2] + r * z });
      }
   }
}

Render3DNode::SceneSignature Render3DNode::BuildSceneSignature()
{
   SceneSignature sig;

   SnapshotVisitor ownSnap;
   VisitParams(ownSnap);
   sig.own = ownSnap.values;

   if (camera != nullptr)
   {
      sig.hasCamera = true;
      SnapshotVisitor camSnap;
      camera->VisitParams(camSnap);
      sig.camera = camSnap.values;
      if (camera->orbitPerBeat != 0.0f)
         sig.animated = true;
   }

   if (const CameraNode* lens = rig != nullptr && rig->lens != nullptr ? rig->lens : camera; lens != nullptr && lens->fit > 0)
   {
      float eye[3];
      ResolveCamera(std::max(1.0f, width) / std::max(1.0f, height), eye, sig.fitView, sig.fitProj);
   }

   for (int i = 0; i < kLightSlots; i++)
   {
      if (lights[i] == nullptr)
         continue;
      sig.hasLight[i] = true;
      SnapshotVisitor lightSnap;
      lights[i]->VisitParams(lightSnap);
      sig.light[i] = lightSnap.values;
      if (lights[i]->orbitPerBeat != 0.0f)
         sig.animated = true;
   }

   const size_t drawCount = mDraw.size();
   sig.hasGeom.assign(drawCount, 0);
   sig.meshRev.assign(drawCount, 0);
   sig.cloudRev.assign(drawCount, 0);
   sig.curveRev.assign(drawCount, 0);
   sig.surfaceTexRev.assign(drawCount, 0);
   sig.material.assign(drawCount, Material());
   sig.mapping.assign(drawCount, MappingTransform());
   sig.modelMatrix.assign(drawCount, Mat4::Identity());
   sig.instanceRev.assign(drawCount, 0);
   sig.instanceCount.assign(drawCount, 0);
   sig.rayHide.assign(drawCount, 0);
   sig.grain.assign(drawCount, 0);
   sig.instanceGroupMatrix.assign(drawCount, Mat4::Identity());

   for (int i = 0; i < (int)drawCount; i++)
   {
      IGeometrySource* source = mDraw[i];
      if (source == nullptr)
         continue;
      sig.hasGeom[i] = 1;
      // Tracked as three separate fields, not XOR-folded - see the comment
      // on SceneSignature in Geometry3DNodes.h for why folding them silently
      // broke cache invalidation for several node types.
      sig.meshRev[i] = source->MeshRevision();
      sig.cloudRev[i] = source->PointCloudRevision();
      sig.curveRev[i] = source->CurveStamp();
      sig.surfaceTexRev[i] = source->SurfaceTextureRevision();
      sig.material[i] = source->GetMaterial();
      sig.rayHide[i] = source->RayHide() | (source->CastsShadow() ? 0 : 1);
      if (const CrumbleNode* crumble = CrumbleNode::Find(source))
         sig.grain[i] = crumble->GrainStamp();
      sig.mapping[i] = source->GetMappingTransform();
      sig.modelMatrix[i] = source->GetModelMatrix();
      // A Transform over GPU points moves them by pointMatrix, not by a new
      // revision or model matrix, so the signature has to see it.
      if (const GpuPoints* gp = source->GetGpuPoints())
      {
         sig.cloudRev[i] = gp->revision;
         sig.modelMatrix[i] = Mat4::Multiply(sig.modelMatrix[i], gp->pointMatrix);
      }
      if (auto* instancer = FindInstancer(source))
      {
         sig.instanceRev[i] = instancer->InstanceRevision();
         // The override (a selectionOnly Delete/Transform's own transform
         // list, see InstanceTransformOverride()) can hold fewer or more
         // entries than the raw instancer - reflected here so a mask/override
         // change that happens not to bump meshRev[i] (it always does today,
         // but this is the honest count either way) still shows up.
         // GPU instances: the texel count, without building the CPU list.
         const GpuPoints* gpuInstances = GpuInstancesFor(source, instancer, sig.material[i]);
         sig.instanceCount[i] = gpuInstances != nullptr ? (size_t)gpuInstances->count
                                                        : ResolveInstanceTransforms(source, instancer).size();
         sig.instanceGroupMatrix[i] = source->GetInstanceGroupMatrix();
      }
      for (int m = kMapRoughness; m < kMapCount; m++)
      {
         if (source->GetMaterialTexture(m) != 0)
            sig.texturedMaterial = true;
      }
   }

   sig.rigRevision = rig != nullptr ? rig->revision : 0;
   sig.envConnected = envInput.IsConnected();
   if (sig.envConnected)
   {
      sig.envRev = envInput.Revision();
      // Revision() only bumps when the HDRI texture itself is (re)uploaded, not
      // when intensity/rotation change - those are read directly as uniforms in
      // CookIfNeeded(), so fold them into the signature too or dragging them
      // wouldn't invalidate the cached render.
      if (auto* env = dynamic_cast<EnvironmentNode*>(envInput.Resolved()))
      {
         sig.envRotation = env->rotation;
         sig.envIntensity = env->intensity;
         sig.envSun = { env->sunThreshold, env->sunAngle, env->sunShadow ? 1.0f : 0.0f, (float)env->sunShadowRes,
                        env->sunShadowFilter };
      }
   }

   return sig;
}

void Render3DNode::CookIfNeeded(int frameId)
{
   if (mLastCookFrame == frameId)
      return;
   mLastCookFrame = frameId;
   CookPicture(frameId);
   RunFinish();
}

void Render3DNode::CookPicture(int frameId)
{
   if (PanoActive())
   {
      CookPano(frameId);
      return;
   }
   if (passes && renderPass == 0)
      CookPasses(frameId);
   if (mCubeColor != 0 || mPano.tex != 0)   // projection went back to Perspective: give the cube memory back
      ReleasePanoTargets();
   mPanoValid = false;
   // Motion blur needs the frame before this one; after a jump or a gap there is none, and nothing smears.
   if (MotionActive())
   {
      mHasPrev = mMotionFrame >= 0 && frameId == mMotionFrame + 1 && !mCurModel.empty();
      if (mHasPrev)
      {
         mPrevModel.swap(mCurModel);
         mPrevViewProj = mCurViewProj;
      }
      mCurModel.clear();
      mMotionFrame = frameId;
   }
   else
   {
      mHasPrev = false;
      mMotionFrame = -1;
      mCurModel.clear();
      mPrevModel.clear();
   }
   // Path trace: the traced image once the view is still, otherwise this frame is raster's.
   if (PathTraceActive())
   {
      if (CookPathTrace(frameId))
         return;
   }
   else if (mPathTrace != nullptr)
      ReleasePathTrace();
   // Owner opt-in until the face toggle is approved; a number 2..15 also sets liveEngineFeatures (1 = defaults).
   static const char* sEngineEnvValue = std::getenv("INFINITE_LIVE_ENGINE");
   static const bool sEngineEnv = sEngineEnvValue != nullptr;
   if (engine >= 2 && !liveEngine)
      liveEngineFeatures = engine == 3 ? 15 : 7;
   if (sEngineEnv && std::atoi(sEngineEnvValue) > 1)
      liveEngineFeatures = std::atoi(sEngineEnvValue) & 15;
   if ((LiveActive() || sEngineEnv) && renderPass == 0 && mFaceOverride < 0 && !SolidActive())
   {
      // Live on export: Supersample averages jittered live frames, as the raster export does (Settle traces its own
      // sub-pixel samples). Pixel-thin geometry such as fur strands needs it.
      if (supersample > 1 && !mInAccumulate && (liveEngineFeatures & 8) == 0 && Transport::Instance().IsOfflineMode())
      {
         mAccumEngine = true;
         const bool ok = Accumulate(frameId);
         mAccumEngine = false;
         if (ok)
            return;
      }
      if (CookEngine(frameId))
         return;
   }
   // Supersampling only ever adds passes on an offline render; a live cook is
   // always the single pass so the real-time cost never changes.
   if (supersample > 1 && !mInAccumulate && renderPass == 0 && Transport::Instance().IsOfflineMode() && Accumulate(frameId))
      return;
   CookOnce(frameId);
}

const char* Render3DNode::OutputLabel(int index) const
{
   static const char* kNames[] = { "image", "depth", "normal", "albedo", "mask", "id" };
   return (passes && index >= 0 && index < 6) ? kNames[index] : "out";
}

unsigned int Render3DNode::GetOutputTexture(int index)
{
   if (index == 0) return GetOutputTexture();
   return (passes && index >= 1 && index <= 5 && mPassValid) ? mPassFbo[index - 1].tex : 0;
}

// Row 7.3: the pass outputs, each drawn by the raster data pass of that name into the shared target, then copied
// out, before the image (any engine) is drawn. Redrawn only when the scene changed, or on every export frame.
namespace
{
   bool gInCookPasses = false;
   const void* gCookPassesSig = nullptr;
   unsigned int gActiveMrtFbo = 0;

   struct MrtState
   {
      unsigned int prog = 0;
      bool progTried = false;
      unsigned int fbo = 0;
      unsigned int depthRbo = 0;
      int w = 0, h = 0;
      unsigned int tex[5] = {};
      // The multisampled twin, resolved one attachment at a time.
      unsigned int msFbo = 0;
      unsigned int msColor[5] = {};
      int msW = 0, msH = 0, msSamples = 0;
      GLenum msFormat = 0;
   };
   std::unordered_map<const Render3DNode*, MrtState> gMrtStates;

   unsigned int EnsureMrtProgram(MrtState& st)
   {
      if (st.progTried)
         return st.prog;
      st.progTried = true;
      GLint maxAtt = 0, maxDb = 0;
      glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxAtt);
      glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDb);
      if (maxAtt < 5 || maxDb < 5)
         return 0u;

      auto compile = [](GLenum type, const char* src) -> unsigned int {
         unsigned int shader = glCreateShader(type);
         glShaderSource(shader, 1, &src, nullptr);
         glCompileShader(shader);
         GLint ok = 0;
         glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
         if (!ok)
         {
            char log[1024];
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            fprintf(stderr, "Render3D MRT shader error: %s\n", log);
            glDeleteShader(shader);
            return 0u;
         }
         return shader;
      };

      std::string fragSrc = R3dAbGlsl(kFragSrc);
      FitTextureUnits(fragSrc);
      fragSrc.insert(fragSrc.find('\n') + 1, "#define INF_MRT_PASSES\n");
      const unsigned int vert = compile(GL_VERTEX_SHADER, kVertSrc);
      const unsigned int frag = compile(GL_FRAGMENT_SHADER, fragSrc.c_str());
      if (vert != 0 && frag != 0)
      {
         unsigned int program = glCreateProgram();
         glBindAttribLocation(program, 0, "aPos");
         glBindAttribLocation(program, 1, "aNormal");
         glBindAttribLocation(program, 2, "aUv");
         glBindAttribLocation(program, 3, "aInstance");
         glBindAttribLocation(program, 7, "aInstanceColor");
         glBindAttribLocation(program, 8, "aVertexColor");
         glBindAttribLocation(program, 9, "aWear");
         glBindFragDataLocation(program, 0, "fragDepthOut");
         glBindFragDataLocation(program, 1, "fragNormalOut");
         glBindFragDataLocation(program, 2, "fragAlbedoOut");
         glBindFragDataLocation(program, 3, "fragMaskOut");
         glBindFragDataLocation(program, 4, "fragIdOut");
         glAttachShader(program, vert);
         glAttachShader(program, frag);
         glLinkProgram(program);
         GLUtil::ForgetUniformLocations();
         GLint linked = 0;
         glGetProgramiv(program, GL_LINK_STATUS, &linked);
         if (linked)
            st.prog = program;
         else
         {
            char log[1024];
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            fprintf(stderr, "Render3D MRT link error: %s\n", log);
            glDeleteProgram(program);
         }
      }
      if (vert != 0) glDeleteShader(vert);
      if (frag != 0) glDeleteShader(frag);
      return st.prog;
   }

   bool EnsureMrtFbo(MrtState& st, GLUtil::Fbo passFbo[5], int w, int h)
   {
      for (int k = 0; k < 5; k++)
         if (!GLUtil::EnsureFbo(passFbo[k], w, h, GL_RGBA16F, "Render3D_Pass"))
            return false;
      bool same = st.fbo != 0 && st.depthRbo != 0 && st.w == w && st.h == h;
      for (int k = 0; same && k < 5; k++)
         if (st.tex[k] != passFbo[k].tex)
            same = false;
      if (same)
         return true;

      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      if (st.fbo == 0)
         glGenFramebuffers(1, &st.fbo);
      if (st.depthRbo == 0)
         glGenRenderbuffers(1, &st.depthRbo);
      glBindRenderbuffer(GL_RENDERBUFFER, st.depthRbo);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
      glBindRenderbuffer(GL_RENDERBUFFER, 0);

      glBindFramebuffer(GL_FRAMEBUFFER, st.fbo);
      for (int k = 0; k < 5; k++)
      {
         glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + k, GL_TEXTURE_2D, passFbo[k].tex, 0);
         st.tex[k] = passFbo[k].tex;
      }
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, st.depthRbo);
      static const GLenum kBufs[5] = {
         GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2,
         GL_COLOR_ATTACHMENT3, GL_COLOR_ATTACHMENT4
      };
      glDrawBuffers(5, kBufs);
      const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      st.w = ok ? w : 0;
      st.h = ok ? h : 0;
      return ok;
   }

   void ReleaseMrtMs(MrtState& st)
   {
      for (unsigned int& rb : st.msColor)
         if (rb != 0) { Bench::GpuMem::ReleaseRenderbuffer(rb); glDeleteRenderbuffers(1, &rb); rb = 0; }
      if (st.msFbo != 0) { glDeleteFramebuffers(1, &st.msFbo); st.msFbo = 0; }
      st.msW = st.msH = st.msSamples = 0;
      st.msFormat = 0;
   }

   // Borrowed buffers are detached after the draw, so a resized image target is not kept alive by this one.
   // False leaves nothing attached.
   bool LendMsBuffers(MrtState& st, unsigned int color, unsigned int depth)
   {
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      glBindFramebuffer(GL_FRAMEBUFFER, st.msFbo);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
      glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
      const bool ok = color == 0 || glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      return ok;
   }

   // Five attachments in the image's own colour format, so each resolves exactly as the one-pass-each path does.
   // The first colour and the depth are the image's own multisampled buffers, lent for the draw (the one-pass-each
   // path writes over them too); the other four are ours. Over budget, the caller keeps drawing pass by pass.
   bool EnsureMrtMsFbo(MrtState& st, GLUtil::Fbo passFbo[5], int w, int h, int samples, GLenum format)
   {
      const double bytes = (double)w * (double)h * samples * (4.0 * (format == GL_RGBA16F ? 8.0 : 4.0));
      if (samples < 2 || bytes > 512.0 * 1024.0 * 1024.0)
      {
         ReleaseMrtMs(st);
         return false;
      }
      for (int k = 0; k < 5; k++)
         if (!GLUtil::EnsureFbo(passFbo[k], w, h, GL_RGBA16F, "Render3D_Pass"))
            return false;
      if (st.msFbo != 0 && st.msW == w && st.msH == h && st.msSamples == samples && st.msFormat == format)
         return true;

      ReleaseMrtMs(st);
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      glGenFramebuffers(1, &st.msFbo);
      glBindFramebuffer(GL_FRAMEBUFFER, st.msFbo);
      static const GLenum kBufs[5] = {
         GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2,
         GL_COLOR_ATTACHMENT3, GL_COLOR_ATTACHMENT4
      };
      auto storage = [&](unsigned int& rb, GLenum fmt, GLenum attachment) {
         glGenRenderbuffers(1, &rb);
         glBindRenderbuffer(GL_RENDERBUFFER, rb);
         glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, fmt, w, h);
         glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, rb);
         Bench::GpuMem::RecordRenderbuffer(rb, Bench::GpuMemCategory::RenderTargets, w, h, fmt, samples, "Render3D_MRT_MSAA");
      };
      for (int k = 1; k < 5; k++)
         storage(st.msColor[k], format, kBufs[k]);
      glBindRenderbuffer(GL_RENDERBUFFER, 0);
      glDrawBuffers(5, kBufs);
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      st.msW = w;
      st.msH = h;
      st.msSamples = samples;
      st.msFormat = format;
      return true;
   }
}

void ReleaseRender3DMrt(const Render3DNode* node)
{
   auto it = gMrtStates.find(node);
   if (it == gMrtStates.end())
      return;
   MrtState& st = it->second;
   if (st.fbo != 0) glDeleteFramebuffers(1, &st.fbo);
   if (st.depthRbo != 0) glDeleteRenderbuffers(1, &st.depthRbo);
   ReleaseMrtMs(st);
   if (st.prog != 0) glDeleteProgram(st.prog);
   gMrtStates.erase(it);
}

void Render3DNode::CookPasses(int frameId)
{
   const SceneSignature sig = BuildSceneSignature();
   if (mPassValid && sig == mPassSig && !Transport::Instance().IsOfflineMode())
      return;
   static const int kPass[5] = { 1, 3, 11, 12, 13 }; // depth, normal, albedo, mask, id
   const int keepSamples = samples;
   if (LiveActive()) samples = 0; // the live image draws single-sample: the shared target keeps its shape
   mPassKeepFloat = floatOutput || HdrActive();
   const int w = GLUtil::TargetSide(width, 16), h = GLUtil::TargetSide(height, 16);
   mPassValid = true;
   const bool prevIn = gInCookPasses;
   const void* prevSig = gCookPassesSig;
   gInCookPasses = true;
   gCookPassesSig = &sig;

   static const bool sNoMrt = std::getenv("INFINITE_R3D_NO_MRT") != nullptr;
   bool didMrt = false;
   if (!sNoMrt && EnsureShader())
   {
      MrtState& st = gMrtStates[this];
      const unsigned int mrtProg = EnsureMrtProgram(st);
      const int wantSamples =
         kSampleCounts[std::max(0, std::min(samples, (int)(sizeof(kSampleCounts) / sizeof(int)) - 1))];
      // Multisampled: the sample count and format are whatever the image's own targets settle on.
      const bool ms = wantSamples > 1;
      unsigned int drawFbo = 0;
      if (mrtProg != 0 && !ms && EnsureMrtFbo(st, mPassFbo, w, h))
         drawFbo = st.fbo;
      else if (mrtProg != 0 && ms && EnsureResources(w, h, wantSamples) && mMsFbo != 0 &&
               EnsureMrtMsFbo(st, mPassFbo, w, h, mActiveSamples, mFloatTarget ? GL_RGBA16F : GL_RGBA8))
      {
         if (LendMsBuffers(st, mMsColor, mMsDepth))
            drawFbo = st.msFbo;
         else
         {
            LendMsBuffers(st, 0, 0);
            ReleaseMrtMs(st);
         }
      }
      if (drawFbo != 0)
      {
         const unsigned int keepFull = mProgramFull;
         const unsigned int keepOpaque = mProgramOpaque;
         const unsigned int keepProg = mProgram;
         const unsigned int keepMrtFbo = gActiveMrtFbo;
         mProgramFull = mrtProg;
         mProgramOpaque = 0;
         mProgram = mrtProg;
         gActiveMrtFbo = drawFbo;
         renderPass = 1; // non-zero data pass: disables beauty-only paths
         mHasSceneBuilt = false;
         CookOnce(frameId);
         gActiveMrtFbo = keepMrtFbo;
         mProgramFull = keepFull;
         mProgramOpaque = keepOpaque;
         mProgram = keepProg;
         didMrt = true;
         if (ms)
         {
            // Resolve into the image's single-sample target, then widen, the same two blits the pass path makes.
            const GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
            glDisable(GL_SCISSOR_TEST);
            for (int k = 0; k < 5; k++)
            {
               glBindFramebuffer(GL_READ_FRAMEBUFFER, st.msFbo);
               glReadBuffer(GL_COLOR_ATTACHMENT0 + k);
               glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mFbo);
               glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
               glBindFramebuffer(GL_READ_FRAMEBUFFER, mFbo);
               glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mPassFbo[k].fbo);
               glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            LendMsBuffers(st, 0, 0);
            if (prevScissor) glEnable(GL_SCISSOR_TEST);
         }
      }
   }

   if (!didMrt)
   {
      for (int k = 0; k < 5; k++)
      {
         renderPass = kPass[k];
         mHasSceneBuilt = false;
         CookOnce(frameId);
         if (mFbo == 0 || !GLUtil::EnsureFbo(mPassFbo[k], w, h, GL_RGBA16F, "Render3D_Pass")) { mPassValid = false; continue; }
         glBindFramebuffer(GL_READ_FRAMEBUFFER, mFbo);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mPassFbo[k].fbo);
         glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
         glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
      }
   }
   gInCookPasses = prevIn;
   gCookPassesSig = prevSig;
   renderPass = 0;
   samples = keepSamples;
   mPassKeepFloat = false;
   mHasSceneBuilt = false; // the image draws over the shared target next
   mPassSig = sig;
}

// This frame's world to last frame's for one source; still when it was not drawn last frame.
Mat4 Render3DNode::MotionDelta(const void* source, const Mat4& model)
{
   if (!mVelocityPass)
      mCurModel[source] = model;
   auto found = mPrevModel.find(source);
   return found != mPrevModel.end() ? Mat4::Multiply(found->second, Mat4::Inverse(model)) : Mat4::Identity();
}

// Row 1.3: the Field material programs the drawn sources use. A new set relinks the forward programs with their
// library; a library that fails to compile relinks without it (the knobs draw).
namespace
{
   // "" when the fragment shader compiles with this material library spliced in, else "GLSL: " + its first error line.
   std::string FragmentErrorWith(const char* frag, const std::string& lib)
   {
      std::string src = R3dAbGlsl(frag);
      FitTextureUnits(src);
      const size_t at = src.find("//@FLD_MAT_LIB@");
      if (at != std::string::npos) src.insert(at, lib);
      const char* p = src.c_str();
      const unsigned int sh = glCreateShader(GL_FRAGMENT_SHADER);
      glShaderSource(sh, 1, &p, nullptr);
      glCompileShader(sh);
      GLint ok = 0;
      glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
      std::string e;
      if (!ok)
      {
         char log[1024] = { 0 };
         glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
         e = log;
         e = "GLSL: " + e.substr(0, std::min(e.find('\n'), (size_t)160));
      }
      glDeleteShader(sh);
      return e;
   }
}

void Render3DNode::SyncFieldPrograms()
{
   if (gActiveMrtFbo != 0)
      return;
   std::vector<int> ids;
   for (IGeometrySource* s : FlattenedGeometry())
      if (s != nullptr)
         if (const int id = s->GetMaterial().fieldProgram) ids.push_back(id);
   unsigned long long key = 0;
   std::string lib = Field::BuildMaterialLibrary(ids, Field::MaterialLang::Glsl, key);
   if (key == mFldKey)
      return;
   mFldKey = key;
   mFldGlsl = std::move(lib);
   if (mProgramFull != 0) glDeleteProgram(mProgramFull);
   if (mProgramOpaque != 0) glDeleteProgram(mProgramOpaque);
   mProgramFull = mProgramOpaque = mProgram = 0;
   mShaderTried = false;
   if (!EnsureShader() && !mFldGlsl.empty())
   {
      // row 1.5: mark the programs that fail alone (their materials draw the knobs), build the rest
      Field::IsolateFailingPrograms(ids, Field::MaterialLang::Glsl,
                                    [](const std::string& one) { return FragmentErrorWith(kFragSrc, one); });
      mFldGlsl = Field::BuildMaterialLibrary(ids, Field::MaterialLang::Glsl, mFldKey);
      if (mProgramFull != 0) glDeleteProgram(mProgramFull);
      if (mProgramOpaque != 0) glDeleteProgram(mProgramOpaque);
      mProgramFull = mProgramOpaque = mProgram = 0;
      mShaderTried = false;
      if (!EnsureShader() && !mFldGlsl.empty())
      {
         mFldGlsl.clear();
         mShaderTried = false;
         EnsureShader();
      }
   }
}

void Render3DNode::CookOnce(int frameId)
{
   if (!EnsureShader())
      return;
   gMipPass++; // a new draw pass: textures without a content stamp get one fresh mip chain each (PrepareSurfaceTexture)

   const int w = mFaceOverride >= 0 ? mFaceSide : GLUtil::TargetSide(width, 16);
   const int h = mFaceOverride >= 0 ? mFaceSide : GLUtil::TargetSide(height, 16);
   const int wantSamples =
      kSampleCounts[std::max(0, std::min(samples, (int)(sizeof(kSampleCounts) / sizeof(int)) - 1))];
   if (!EnsureResources(w, h, wantSamples))
      return;

   // Motion blur: the same scene first, drawn as how far each pixel moved, kept for the blur at the end.
   if (MotionActive() && mHasPrev && !mVelocityPass && mFaceOverride < 0 &&
       GLUtil::EnsureFbo(mVelocity, w, h, GL_RGBA8, "Render3D_Velocity"))
   {
      mVelocityPass = true;
      CookOnce(frameId);
      mVelocityPass = false;
      glBindFramebuffer(GL_READ_FRAMEBUFFER, mFbo);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mVelocity.fbo);
      glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
   }

   // Pull any textures the geometry wants before we start drawing. A container cooks first: what it hands out, and
   // its children's own sources, follow from that.
   CookContainers(frameId);
   CollectDraw();
   for (int i = 0; i < (int)mDraw.size(); i++)
   {
      if (auto* node = dynamic_cast<INode*>(mDraw[i]))
         node->CookIfNeeded(frameId);
   }
   // After the geometry cooks: a Material's Field Pixel registers its program in that cook, so a one-frame render
   // (row 1.4) has the program in the shader on frame 1.
   SyncFieldPrograms();
   if (!EnsureShader())
      return;

   // An Environment node patched into the env slot. envInput is an ordinary
   // image cable, but the environment sample needs more than a texture handle
   // - rotation, its own intensity, and the mip count for the roughness-to-LOD
   // approximation - so the source is resolved and read directly rather than
   // going through Pull().
   unsigned int envTex = 0;
   float envRotationRad = 0.0f;
   float envHdriIntensity = 1.0f;
   float envMaxLod = 0.0f;
   if (envInput.IsConnected())
   {
      INode* envNode = envInput.Resolved();
      if (auto* env = dynamic_cast<EnvironmentNode*>(envNode))
      {
         env->CookIfNeeded(frameId);
         envTex = env->GetEnvironmentTexture();
         envRotationRad = env->rotation * (float)M_PI / 180.0f;
         envHdriIntensity = env->intensity;
         envMaxLod = env->MaxLod();
      }
   }
   const bool hasEnvMap = envTex != 0;

   // Nothing that could change a pixel has moved since the last cook -
   // mColorTex (and mSceneColorTex) already hold the right image, so skip
   // the shadow/opaque/transmissive passes entirely and reuse them. Offline
   // export can't trust this: some upstream sources' revisions don't tick on
   // every export frame (e.g. a particle sim's fixed-step accumulator, or an
   // albedo-only animated texture BuildSceneSignature doesn't track), which
   // would silently recapture the prior frame's pixels under a new
   // timestamp - so a take always redraws, matching NodeViewport's fix.
   SceneSignature localSig;
   if (!gInCookPasses)
   {
      localSig = BuildSceneSignature();
      if (mFaceOverride < 0 && mHasSceneBuilt && localSig == mSceneBuilt && !Transport::Instance().IsOfflineMode())
      {
         mLastUploads = 0;
         return;
      }
      mSceneBuilt = localSig;
      mHasSceneBuilt = true;
   }
   const SceneSignature& sceneSig = (gInCookPasses && gCookPassesSig != nullptr)
      ? *static_cast<const SceneSignature*>(gCookPassesSig)
      : localSig;
   NodeWorkCounter()++;
   Bench::GpuTimerRing* benchPassRing = Bench::Render3DPassSplit() ? Bench::NodeGpuRing() : nullptr;
   Bench::ConditionalGpuStageTimer benchGpu(benchPassRing ? nullptr : Bench::NodeGpuRing(), "render3d", frameId);

   const float aspect = (float)w / (float)h;

   float eye[3];
   Mat4 view, proj;
   ResolveCamera(aspect, eye, view, proj);
   if (mFaceOverride >= 0)
   {
      // One 90 degree face of the cube around the eye, in the GL cube map's
      // face order and orientation. The basis turns with the camera's orbit
      // but stays level (world up), so a 360 or a dome never has a tilted
      // horizon; elevation only moves the eye.
      static const float kFaceDir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
      static const float kFaceUp[6][3] = { { 0, -1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 }, { 0, -1, 0 } };
      float fwd[3] = { -view.m[2], 0.0f, -view.m[10] };
      const float flen = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
      if (flen > 1e-4f) { fwd[0] /= flen; fwd[2] /= flen; }
      else { fwd[0] = 0.0f; fwd[2] = -1.0f; } // looking straight up or down
      const float basis[3][3] = { { -fwd[2], 0.0f, fwd[0] }, // right
                                  { 0.0f, 1.0f, 0.0f },      // up
                                  { -fwd[0], 0.0f, -fwd[2] } }; // back
      float dir[3], up[3], target[3];
      for (int k = 0; k < 3; k++)
      {
         dir[k] = up[k] = 0.0f;
         for (int a = 0; a < 3; a++)
         {
            dir[k] += basis[a][k] * kFaceDir[mFaceOverride][a];
            up[k] += basis[a][k] * kFaceUp[mFaceOverride][a];
         }
         target[k] = eye[k] + dir[k];
      }
      view = Mat4::LookAt(eye, target, up);
      proj = Mat4::Perspective(3.14159265f * 0.5f, 1.0f, nearPlane, farPlane);
   }
   mLastCamera.view = view;
   mLastCamera.proj = proj;
   mLastCamera.eye[0] = eye[0]; mLastCamera.eye[1] = eye[1]; mLastCamera.eye[2] = eye[2];
   mLastCamera.valid = true;
   if (mJitterIndex >= 0)
   {
      // Sub-pixel offset for supersampling: a Halton(2,3) point, in clip
      // units. A perspective matrix shifts through its z column (it is divided
      // by w = -z), an orthographic one through the translation.
      auto halton = [](int i, int base) { float f = 1.0f, r = 0.0f; while (i > 0) { f /= (float)base; r += f * (float)(i % base); i /= base; } return r; };
      const float jx = (halton(mJitterIndex + 1, 2) - 0.5f) * 2.0f / (float)w;
      const float jy = (halton(mJitterIndex + 1, 3) - 0.5f) * 2.0f / (float)h;
      if (proj.m[11] != 0.0f) { proj.m[8] += jx; proj.m[9] += jy; }
      else { proj.m[12] += jx; proj.m[13] += jy; }
   }
   const Mat4 viewProj = Mat4::Multiply(proj, view);
   if (MotionActive() && !mVelocityPass)
      mCurViewProj = viewProj;
   // Camera basis in world space for billboarding point-cloud sprites - rows
   // of the view matrix's rotation part (see Mat4::LookAt), not columns.
   const float camRight[3] = { view.m[0], view.m[4], view.m[8] };
   const float camUp[3] = { view.m[1], view.m[5], view.m[9] };

   // Gather lights: patched Light nodes win, otherwise the built-in one.
   float lightDirs[kMaxLights * 3] = { 0 };
   float lightAims[kMaxLights * 3] = { 0 };
   float lightCols[kMaxLights * 3] = { 0 };
   float lightPower[kMaxLights] = { 0 };
   int lightTypes[kMaxLights] = { 0 };
   float lightSpotAngle[kMaxLights];
   float lightSpotPenumbra[kMaxLights];
   float lightArea[kMaxLights * 2];
   float lightTerms[kMaxLights * 4];
   float lightCutoff[kMaxLights] = {};
   float iesTab[128] = {};
   std::vector<const std::vector<float>*> iesRows;
   // Row 4.2: a light's IES profile, azimuth-averaged into one of four 32-sample rows.
   auto iesSlot = [&](const RigLight& l) -> float
   {
      if (l.ies.empty() || !(l.type == 1 || l.type == 4)) return 0.0f;
      auto tab = engine::LoadIes(AppPaths::FsPath(l.ies));
      if (!tab) return 0.0f;
      for (size_t k = 0; k < iesRows.size(); k++) if (iesRows[k] == tab.get()) return float(k + 1);
      if (iesRows.size() >= 4) return 0.0f;
      const size_t r = iesRows.size(); iesRows.push_back(tab.get());
      for (int v = 0; v < engine::kIesV; v++)
      {
         float sum = 0.0f;
         for (int h = 0; h < engine::kIesH; h++) sum += (*tab)[(size_t)(h * engine::kIesV + v)];
         iesTab[r * 32 + (size_t)v] = sum / (float)engine::kIesH;
      }
      return float(r + 1);
   };
   RigLight caster;   // the first light's shadow settings; the built-in light keeps the defaults
   for (int i = 0; i < kMaxLights; i++)
   {
      lightTerms[i * 4 + 0] = lightTerms[i * 4 + 1] = lightTerms[i * 4 + 2] = 1.0f;
      lightTerms[i * 4 + 3] = 0.25f;
      lightSpotAngle[i] = 45.0f;
      lightSpotPenumbra[i] = 0.2f;
      lightArea[i * 2] = lightArea[i * 2 + 1] = 1.0f;
   }
   int lightCount = 0;
   if (rig != nullptr && rig->hasLights)
   {
      for (const RigLight& l : rig->lights)
      {
         if (lightCount >= kMaxLights)
            break;
         for (int k = 0; k < 3; k++)
         {
            lightDirs[lightCount * 3 + k] = l.vec[k];
            lightAims[lightCount * 3 + k] = l.aim[k];
            lightCols[lightCount * 3 + k] = l.color[k];
         }
         lightPower[lightCount] = l.intensity;
         lightTypes[lightCount] = l.type;
         // An area light carries its shape and spread in the spot slots (as the GPU light record does).
         lightSpotAngle[lightCount] = l.type == 5 ? float(l.areaShape) : l.spotAngle;
         lightSpotPenumbra[lightCount] = l.type == 5 ? l.areaSpread : l.spotPenumbra;
         lightArea[lightCount * 2 + 0] = std::max(0.01f, l.areaW);
         lightArea[lightCount * 2 + 1] = std::max(0.01f, l.areaH);
         const float terms[4] = { l.diffuse, l.specular, l.transmission, l.falloff };
         std::memcpy(&lightTerms[lightCount * 4], terms, sizeof(terms));
         lightCutoff[lightCount] = l.cutoff;
         if (l.type == 1 || l.type == 4) lightArea[lightCount * 2 + 1] = iesSlot(l);
         if (lightCount == 0)
            caster = l;
         lightCount++;
      }
   }
   for (int i = 0; i < kLightSlots && (rig == nullptr || !rig->hasLights); i++)
   {
      if (lights[i] == nullptr)
         continue;
      float vec[3];
      lights[i]->ComputeVector(vec);
      lightDirs[lightCount * 3 + 0] = vec[0];
      lightDirs[lightCount * 3 + 1] = vec[1];
      lightDirs[lightCount * 3 + 2] = vec[2];
      const float vecLen = std::max(1e-4f, std::sqrt(vec[0] * vec[0] + vec[1] * vec[1] + vec[2] * vec[2]));
      for (int k = 0; k < 3; k++)
         lightAims[lightCount * 3 + k] = -vec[k] / vecLen;   // a node's own spot or area faces the origin
      RigLight l;
      l.From(*lights[i]);
      std::memcpy(&lightCols[lightCount * 3], l.color, sizeof(l.color));
      lightPower[lightCount] = l.intensity;
      lightTypes[lightCount] = l.type;
      // An area light carries its shape and spread in the spot slots (as the GPU light record does).
      lightSpotAngle[lightCount] = l.type == 5 ? float(l.areaShape) : l.spotAngle;
      lightSpotPenumbra[lightCount] = l.type == 5 ? l.areaSpread : l.spotPenumbra;
      lightArea[lightCount * 2 + 0] = std::max(0.01f, l.areaW);
      lightArea[lightCount * 2 + 1] = std::max(0.01f, l.areaH);
      const float terms[4] = { l.diffuse, l.specular, l.transmission, l.falloff };
      std::memcpy(&lightTerms[lightCount * 4], terms, sizeof(terms));
      lightCutoff[lightCount] = l.cutoff;
      if (l.type == 1 || l.type == 4) lightArea[lightCount * 2 + 1] = iesSlot(l);
      if (lightCount == 0)
         caster = l;
      lightCount++;
   }
   // The sun an Environment node took out of its image: one more light, at the end so no item's
   // light mask moves. It casts when nothing ahead of it does.
   int ci = 0;   // the light that casts the shadow
   if (auto* env = dynamic_cast<EnvironmentNode*>(envInput.IsConnected() ? envInput.Resolved() : nullptr))
   {
      float sunDir[3], sunLight[3];
      if (lightCount < kMaxLights && env->Sun(sunDir, sunLight))
      {
         const float c = std::cos(envRotationRad), sn = std::sin(envRotationRad);
         lightDirs[lightCount * 3 + 0] = sunDir[0] * c + sunDir[2] * sn;
         lightDirs[lightCount * 3 + 1] = sunDir[1];
         lightDirs[lightCount * 3 + 2] = -sunDir[0] * sn + sunDir[2] * c;
         const float peak = std::max({ sunLight[0], sunLight[1], sunLight[2], 1e-6f });
         for (int k = 0; k < 3; k++)   // the shader takes colours in sRGB
            lightCols[lightCount * 3 + k] = ColorSpace::LinearToSrgb(sunLight[k] / peak);
         lightPower[lightCount] = peak * envHdriIntensity;
         lightTypes[lightCount] = 0;
         if (env->sunShadow && (lightCount == 0 || !caster.castShadow))
         {
            ci = lightCount;
            caster = RigLight();
            caster.shadowSoft = std::max(0.0f, env->sunAngle) / 0.526f * std::max(0.0f, env->sunShadowFilter);
            caster.shadowRes = env->sunShadowRes;
         }
         lightCount++;
      }
   }
   if (lightCount == 0)
   {
      const float lightAzimuthRad = lightAzimuth * (float)M_PI / 180.0f;
      const float lightElevationRad = lightElevation * (float)M_PI / 180.0f;
      const float le = std::cos(lightElevationRad);
      lightDirs[0] = le * std::cos(lightAzimuthRad);
      lightDirs[1] = std::sin(lightElevationRad);
      lightDirs[2] = le * std::sin(lightAzimuthRad);
      lightCols[0] = lightColor[0]; lightCols[1] = lightColor[1]; lightCols[2] = lightColor[2];
      lightPower[0] = lightIntensity;
      lightTypes[0] = 0;
      lightCount = 1;
   }
   if (!mVelocityPass && mFaceOverride < 0)
      StashPathTraceLights(lightCount, lightTypes, lightDirs, lightAims, lightCols, lightPower, lightSpotAngle,
                           lightSpotPenumbra, lightArea, lightTerms, lightCutoff);
   // Probes light raster's own frames; the tracers find their own bounce light.
   static const bool sEngineEnvSet = std::getenv("INFINITE_LIVE_ENGINE") != nullptr;
   if (!mVelocityPass && mFaceOverride < 0 && !PathTraceActive() && !LiveActive() && !sEngineEnvSet && !SolidActive() && !probesOff && !gInCookPasses)
      UpdateProbes(sceneSig);

   // --- shadow pass ---------------------------------------------------
   // Depth from the light's point of view, rendered before the main pass and
   // sampled by it. Only the first light casts, and only when it has a
   // direction: a point light would need a depth cube map and six passes.
   bool shadowsActive = false;
   float shadowBiasDepth = shadowBias;
   const float casterSoftness = shadowSoftness * caster.shadowSoft;
   float shadowKernel = casterSoftness;   // filter radius in shadow texels (an area light's widest)
   float penumbraScale = 0.0f;
   constexpr float kMaxShadowKernel = 48.0f;
   if ((shadowsEnabled || (SolidActive() && solidShadows)) && !mVelocityPass && (renderPass == 0 || renderPass == 8) && caster.castShadow && lightTypes[ci] != 1 && EnsureShadowShader())
   {
      const int quality = caster.shadowRes > 0 ? caster.shadowRes - 1 : shadowQuality;
      const int wantSize = kShadowSizes[std::max(0, std::min(quality, 2))];
      float sceneLo[3], sceneHi[3];
      if (EnsureShadowResources(wantSize) && SceneBounds(sceneLo, sceneHi))
      {
         Bench::ConditionalGpuStageTimer benchShadow(benchPassRing, "r3d_shadow", frameId);
         const float centre[3] = { (sceneLo[0]+sceneHi[0])*0.5f,
                                   (sceneLo[1]+sceneHi[1])*0.5f,
                                   (sceneLo[2]+sceneHi[2])*0.5f };
         const float radius = std::max(0.01f,
            0.5f * std::sqrt((sceneHi[0]-sceneLo[0])*(sceneHi[0]-sceneLo[0]) +
                             (sceneHi[1]-sceneLo[1])*(sceneHi[1]-sceneLo[1]) +
                             (sceneHi[2]-sceneLo[2])*(sceneHi[2]-sceneLo[2])));

         // The light sits outside the bounding sphere looking at its centre, and
         // the ortho box is fitted to that sphere. Fitting to the scene rather
         // than using a fixed volume is what keeps texel density usable whether
         // the scene is a centimetre or a hundred units across.
         const float* casterVec = &lightDirs[ci * 3];
         float dir[3] = { casterVec[0], casterVec[1], casterVec[2] };
         const float dirLen = std::sqrt(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
         if (dirLen > 1e-5f) { dir[0] /= dirLen; dir[1] /= dirLen; dir[2] /= dirLen; }
         else { dir[0] = 0.0f; dir[1] = 1.0f; dir[2] = 0.0f; }

         const float eye[3] = { centre[0] + dir[0] * radius * 2.5f,
                                centre[1] + dir[1] * radius * 2.5f,
                                centre[2] + dir[2] * radius * 2.5f };
         // A light pointing straight down would make the view matrix's up
         // vector parallel to its direction, which degenerates.
         // A light pointing straight down would make the view matrix's up
         // vector parallel to its direction, which degenerates.
         const float upY[3] = { 0.0f, 1.0f, 0.0f };
         const float upZ[3] = { 0.0f, 0.0f, 1.0f };
         const Mat4 lightView =
            Mat4::LookAt(eye, centre, (std::fabs(dir[1]) > 0.99f) ? upZ : upY);
         // Clip start: depth from the light's own position, which sits at the light's distance
         // from the centre for a positioned light and outside the scene for a direction.
         float clipNear = caster.shadowClip;
         if (lightTypes[ci] == 4 || lightTypes[ci] == 5)
         {
            const float toLight = std::sqrt((casterVec[0] - centre[0]) * (casterVec[0] - centre[0]) +
                                            (casterVec[1] - centre[1]) * (casterVec[1] - centre[1]) +
                                            (casterVec[2] - centre[2]) * (casterVec[2] - centre[2]));
            clipNear += radius * 2.5f - toLight;
         }
         clipNear = std::clamp(clipNear, 0.05f, radius * 4.0f);
         const Mat4 lightProj = Mat4::Orthographic(radius * 1.2f, 1.0f,
                                                   clipNear, radius * 5.0f);
         mLightViewProj = Mat4::Multiply(lightProj, lightView);
         // The bias is a distance in the scene, at least the size of the filtered shadow texels.
         // The depth map spans the whole scene, so a bias in depth units grew with the floor and
         // lifted shadows off whatever cast them.
         const float shadowTexelWorld = 2.4f * radius / (float)mShadowSize;
         // An area light's penumbra is a share of its size in the scene, not a fixed number of texels:
         // a 5 m panel blurs as far on a 1 m scene as on a 100 m one (item 13 of the param audit).
         if (lightTypes[ci] == 5)
         {
            // Penumbra width = light size x (receiver - blocker) / (light - blocker); the light-to-blocker
            // distance is taken as the light's distance to the scene centre.
            const float toLight = std::max(0.05f, std::sqrt((casterVec[0] - centre[0]) * (casterVec[0] - centre[0]) +
                                                            (casterVec[1] - centre[1]) * (casterVec[1] - centre[1]) +
                                                            (casterVec[2] - centre[2]) * (casterVec[2] - centre[2])));
            const float size = std::max(lightArea[ci * 2], lightArea[ci * 2 + 1]);
            penumbraScale = 0.5f * size * (radius * 5.0f - clipNear) / (toLight * shadowTexelWorld);
            shadowKernel = std::max(2.5f, std::min(kMaxShadowKernel, casterSoftness + size / shadowTexelWorld));
         }
         shadowBiasDepth = (shadowBias + 2.5f * shadowTexelWorld * std::max(1.0f, std::min(casterSoftness, 2.0f))) /
                           (radius * 5.0f - clipNear);

         GLint prevFboShadow = 0, prevViewportShadow[4];
         glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFboShadow);
         glGetIntegerv(GL_VIEWPORT, prevViewportShadow);
         const GLboolean prevScissorShadow = glIsEnabled(GL_SCISSOR_TEST);
         glDisable(GL_SCISSOR_TEST);

         glBindFramebuffer(GL_FRAMEBUFFER, mShadowFbo);
         glViewport(0, 0, mShadowSize, mShadowSize);
         glClearDepth(1.0);
         glClear(GL_DEPTH_BUFFER_BIT);
         glEnable(GL_DEPTH_TEST);
         glDepthFunc(GL_LESS);
         glDepthMask(GL_TRUE);
         // Both sides are written: a flat plate has no back to cast from, and the side facing the
         // light is what keeps a shadow attached where an object meets the ground.
         glDisable(GL_CULL_FACE);

         glUseProgram(mShadowProgram);
         glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mShadowProgram, "uLightViewProj"),
                            1, GL_FALSE, mLightViewProj.m);

         for (int i = 0; i < (int)mDraw.size(); i++)
         {
            IGeometrySource* source = mDraw[i];
            if (source == nullptr || mGpu[i].vao == 0 || mGpu[i].indexCount == 0 || !source->CastsShadow() ||
                (ci < 32 && ((source->ShadowMask() >> ci) & 1u) == 0)) // row 4.2: shadow linking
               continue;
            glBindVertexArray(mGpu[i].vao);
            const Mat4 model = source->GetModelMatrix();
            auto* instancer = FindInstancer(source);
            const GpuPoints* gpuInstances = GpuInstancesFor(source, instancer, source->GetMaterial());
            const int instanceCount = gpuInstances != nullptr ? gpuInstances->count : mGpu[i].instanceCount;
            const bool instanced = instancer != nullptr && instanceCount > 0 &&
                                   (mGpu[i].instanceAttribsOn || gpuInstances != nullptr);
            glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mShadowProgram, "uModel"), 1, GL_FALSE, model.m);
            glUniform1i(INFINITE_UNIFORM_LOC(mShadowProgram, "uInstanced"), instanced ? 1 : 0);
            glUniform1i(INFINITE_UNIFORM_LOC(mShadowProgram, "uGpuPoints"), (instanced && gpuInstances) ? 1 : 0);
            if (instanced && gpuInstances != nullptr)
               BindGpuInstances(mShadowProgram, *gpuInstances, *instancer, source->GetInstanceGroupMatrix());
            // Fur's strands stay out: a shadow map can't resolve them, and they would blot the coat.
            const Mesh& shadowMesh = source->GetMesh();
            const GLsizei castCount = shadowMesh.twoSided ? (GLsizei)std::min<unsigned>(mGpu[i].indexCount, shadowMesh.ribbonStart)
                                                          : (GLsizei)mGpu[i].indexCount;
            if (castCount == 0)
               continue;
            if (instanced)
               glDrawElementsInstanced(GL_TRIANGLES, castCount, GL_UNSIGNED_INT,
                                       nullptr, (GLsizei)instanceCount);
            else
               glDrawElements(GL_TRIANGLES, castCount, GL_UNSIGNED_INT, nullptr);
         }

         glBindVertexArray(0);
         glEnable(GL_CULL_FACE);
         glCullFace(GL_BACK);
         glBindFramebuffer(GL_FRAMEBUFFER, prevFboShadow);
         glViewport(prevViewportShadow[0], prevViewportShadow[1],
                    prevViewportShadow[2], prevViewportShadow[3]);
         if (prevScissorShadow)
            glEnable(GL_SCISSOR_TEST);
         shadowsActive = true;
      }
   }

   // --- save the GL state the 2D pipeline relies on -------------------
   Bench::ConditionalGpuStageTimer benchOpaque(benchPassRing, "r3d_opaque", frameId);
   GLint prevFbo = 0, prevViewport[4];
   glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
   glGetIntegerv(GL_VIEWPORT, prevViewport);
   const GLboolean prevDepth = glIsEnabled(GL_DEPTH_TEST);
   const GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
   const GLboolean prevBlend = glIsEnabled(GL_BLEND);

   // The 2D pipeline and ImGui both leave state behind. Scissor in particular
   // is left enabled with the UI's clip rect, which silently discards every
   // fragment we draw into our own framebuffer.
   const GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
   GLint prevScissorBox[4];
   glGetIntegerv(GL_SCISSOR_BOX, prevScissorBox);
   glDisable(GL_SCISSOR_TEST);
   glDisable(GL_RASTERIZER_DISCARD);
   glDisable(GL_STENCIL_TEST);
   glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
   glDepthMask(GL_TRUE);

   const bool multisampling = (gActiveMrtFbo == 0) && mActiveSamples > 1 && mMsFbo != 0;
   glBindFramebuffer(GL_FRAMEBUFFER, gActiveMrtFbo != 0 ? gActiveMrtFbo : (multisampling ? mMsFbo : mFbo));
   glViewport(0, 0, w, h);
   glClearDepth(1.0);
   if (gActiveMrtFbo != 0)
   {
      const float cDepth[4]  = { 1.0f, 1.0f, 1.0f, bgOpacity };
      const float cNormal[4] = { 0.5f, 0.5f, 0.5f, bgOpacity };
      const float cZero[4]   = { 0.0f, 0.0f, 0.0f, bgOpacity };
      glClearBufferfv(GL_COLOR, 0, cDepth);
      glClearBufferfv(GL_COLOR, 1, cNormal);
      glClearBufferfv(GL_COLOR, 2, cZero);
      glClearBufferfv(GL_COLOR, 3, cZero);
      glClearBufferfv(GL_COLOR, 4, cZero);
      glClear(GL_DEPTH_BUFFER_BIT);
   }
   else
   {
      if (mVelocityPass)
         glClearColor(0.5f, 0.5f, 0.0f, 0.0f);
      else if (renderPass == 1 || renderPass == 2 || renderPass == 5 || renderPass == 8 || renderPass == 9)
         glClearColor(1.0f, 1.0f, 1.0f, bgOpacity);
      else if (renderPass == 3)
         glClearColor(0.5f, 0.5f, 0.5f, bgOpacity);
      else if (renderPass == 6 || renderPass == 7 || renderPass == 10 || renderPass >= 11)
         glClearColor(0.0f, 0.0f, 0.0f, bgOpacity);
      else
         glClearColor(bgColor[0], bgColor[1], bgColor[2], bgOpacity);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
   }

   // HDRI background: drawn first, into the just-cleared buffer, so it needs
   // neither depth testing nor a depth write - every geometry draw that
   // follows simply paints over it in the usual way.
   // A data pass keeps its own clear value; the Environment pass always shows the world,
   // the gradient one when no HDRI is patched in.
   // Row 4.1: with fog on, the plain clear colour is drawn by the same shader so the fog lies in front of it too.
   const bool fogPlainBg = renderPass == 0 && fogDensity > 0.0f && !(hasEnvMap && envAsBackground);
   mEnvBgDrawn = ((hasEnvMap && envAsBackground && renderPass == 0) || renderPass == 10 || fogPlainBg) && !mVelocityPass;
   if (mEnvBgDrawn && EnsureEnvBgShader())
   {
      if (mEnvBgVao == 0)
         glGenVertexArrays(1, &mEnvBgVao);
      const Mat4 invViewProj = Mat4::Inverse(viewProj);

      glDisable(GL_DEPTH_TEST);
      glDisable(GL_CULL_FACE);
      glDisable(GL_BLEND);
      glDepthMask(GL_FALSE);

      glUseProgram(mEnvBgProgram);
      glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uInvViewProj"), 1, GL_FALSE, invViewProj.m);
      glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uCamPos"), 1, eye);
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, envTex);
      glUniform1i(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uEnvMap"), 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uHasEnvMap"), hasEnvMap ? 1 : 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uEnvRotation"), envRotationRad);
      glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uEnvSky"), 1, envSky);
      {
         float fc[3];
         for (int k = 0; k < 3; k++) fc[k] = ColorSpace::SrgbToLinear(std::clamp(fogColor[k], 0.0f, 1.0f));
         glUniform4f(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uFog"), std::max(0.0f, fogDensity), 0.0f, std::clamp(fogFalloff, 0.0f, 1.0f), 0.0f);
         glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uFogLo"), 1, fogMin);
         glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uFogHi"), 1, fogMax);
         glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uFogColor"), 1, fc);
         glUniform4f(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uPlainBg"), bgColor[0], bgColor[1], bgColor[2], fogPlainBg ? 1.0f : 0.0f);
      }
      glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uEnvHorizon"), 1, envHorizon);
      glUniform3fv(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uEnvGround"), 1, envGround);
      glUniform1f(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uEnvIntensity"), envIntensity * envHdriIntensity);
      glUniform1f(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uExposure"), exposure);
      glUniform1i(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uTonemap"), HdrActive() ? 0 : tonemap);
      glUniform1f(INFINITE_UNIFORM_LOC(mEnvBgProgram, "uBgOpacity"), bgOpacity);

      glBindVertexArray(mEnvBgVao);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      glBindVertexArray(0);
      glUseProgram(0);
      glDepthMask(GL_TRUE);
   }

   if (depthTest)
   {
      glEnable(GL_DEPTH_TEST);
      glDepthFunc(GL_LESS);
   }
   else
   {
      glDisable(GL_DEPTH_TEST);
   }

   if (backfaceCull)
   {
      glEnable(GL_CULL_FACE);
      glCullFace(GL_BACK);
      glFrontFace(GL_CCW);
   }
   else
   {
      glDisable(GL_CULL_FACE);
   }

   glEnable(GL_BLEND);
   glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
   if (rig != nullptr && rig->wireframe)
      glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

   // The mesh programs write gl_ClipDistance 0..3; only they draw while these are on.
   const bool clipOn = rig != nullptr && rig->clipOn;
   for (int k = 0; clipOn && k < 4; k++)
      glEnable(GL_CLIP_DISTANCE0 + k);
   mProgram = mProgramFull;
   mLastTriangles = 0;
   mLastDrawCalls = 0;
   mLastUploads = 0;

   // Frame-wide uniforms go to both programs, so a draw can switch between
   // them (drawSlot) without re-sending any of this.
   for (const unsigned int program : { mProgramOpaque, mProgramFull })
   {
      if (program == 0)
         continue;
      mProgram = program;
      glUseProgram(mProgram);
      glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uViewProj"), 1, GL_FALSE, viewProj.m);
      glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uView"), 1, GL_FALSE, view.m);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uCamRight"), 1, camRight);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uCamUp"), 1, camUp);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSpriteShape"), spriteShape);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSpriteSizeMode"), spriteSizeMode);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uLightDir"), kMaxLights, lightDirs);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uLightAim"), kMaxLights, lightAims);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uWire"), rig != nullptr && rig->wireframe ? 1 : 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uClipOn"), clipOn ? 1 : 0);
      if (clipOn)
         glUniform4fv(INFINITE_UNIFORM_LOC(mProgram, "uClipPlane"), 4, &rig->clip[0][0]);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uLightColor"), kMaxLights, lightCols);
      glUniform1fv(INFINITE_UNIFORM_LOC(mProgram, "uLightIntensity"), kMaxLights, lightPower);
      glUniform1iv(INFINITE_UNIFORM_LOC(mProgram, "uLightType"), kMaxLights, lightTypes);
      glUniform1fv(INFINITE_UNIFORM_LOC(mProgram, "uLightSpotAngle"), kMaxLights, lightSpotAngle);
      glUniform1fv(INFINITE_UNIFORM_LOC(mProgram, "uLightSpotPenumbra"), kMaxLights, lightSpotPenumbra);
      glUniform2fv(INFINITE_UNIFORM_LOC(mProgram, "uLightArea"), kMaxLights, lightArea);
      glUniform4fv(INFINITE_UNIFORM_LOC(mProgram, "uLightTerms"), kMaxLights, lightTerms);
      glUniform1fv(INFINITE_UNIFORM_LOC(mProgram, "uLightCutoff"), kMaxLights, lightCutoff);
      glUniform4fv(INFINITE_UNIFORM_LOC(mProgram, "uIesTab"), 32, iesTab);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uLightCount"), lightCount);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uFldTime"), (float)Transport::Instance().Seconds());
      const float rigAmbient[3] = { ambientColor[0] + (rig != nullptr ? rig->ambient[0] : 0.0f),
                                    ambientColor[1] + (rig != nullptr ? rig->ambient[1] : 0.0f),
                                    ambientColor[2] + (rig != nullptr ? rig->ambient[2] : 0.0f) };
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uAmbient"), 1, rigAmbient);
      {
         const bool probes = mProbeValid && mProbeTex != 0 && !probesOff;
         glActiveTexture(GL_TEXTURE16);
         glBindTexture(GL_TEXTURE_3D, probes ? mProbeTex : 0);
         glBindSampler(16, 0);
         glActiveTexture(GL_TEXTURE0);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uProbeTex"), 16);
         glActiveTexture(GL_TEXTURE17);
         glBindTexture(GL_TEXTURE_3D, probes ? mProbeDepthTex : 0);
         glBindSampler(17, 0);
         glActiveTexture(GL_TEXTURE0);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uProbeDepth"), 17);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uHasProbes"), probes ? 1 : 0);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uProbeLo"), 1, mProbeLo);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uProbeStep"), 1, mProbeStep);
         glUniform3iv(INFINITE_UNIFORM_LOC(mProgram, "uProbeDims"), 1, mProbeDims);
      }
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uRim"), rimIntensity);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uCamPos"), 1, eye);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uExposure"), exposure);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uTonemap"), HdrActive() ? 0 : tonemap);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uRenderPass"), renderPass);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uPassMask"), std::clamp(passMask, 0, 255));
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uVelocity"), mVelocityPass ? 1 : 0);
      if (mVelocityPass)
      {
         const float reach = std::max(1.0f, motionMax * (float)h / 1080.0f);
         glUniform2f(INFINITE_UNIFORM_LOC(mProgram, "uVelocityScale"), 0.5f * (float)w / (2.0f * reach),
                     0.5f * (float)h / (2.0f * reach));
         glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uPrevViewProj"), 1, GL_FALSE, mPrevViewProj.m);
      }
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMistStart"), mistStart);
      {
         // Fog (row 4.1): the same medium the Metal engines trace.
         float fc[3];
         for (int k = 0; k < 3; k++) fc[k] = ColorSpace::SrgbToLinear(std::clamp(fogColor[k], 0.0f, 1.0f));
         glUniform4f(INFINITE_UNIFORM_LOC(mProgram, "uFog"), std::max(0.0f, fogDensity), std::clamp(fogAnisotropy, -0.95f, 0.95f),
                     std::clamp(fogFalloff, 0.0f, 1.0f), 0.0f);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uFogLo"), 1, fogMin);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uFogHi"), 1, fogMax);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uFogColor"), 1, fc);
      }
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMistDepth"), mistDepth);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMistFalloff"), mistFalloff == 1 ? 1.0f : mistFalloff == 2 ? 0.5f : 2.0f);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMistIntensity"), mistIntensity);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMistHeight"), mistHeight);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uPassThreshold"), passThreshold);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSolid"), SolidActive() ? 1 : 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSolidLighting"), solidLighting);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSolidColor"), solidColor);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uSolidSingle"), 1, solidSingle);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uMatcap"), matcap);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSolidSpecular"), solidSpecular ? 1 : 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uStudioWorld"), studioWorld ? 1 : 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uStudioRotation"), studioRotation * 3.14159265f / 180.0f);
      glUniform4f(INFINITE_UNIFORM_LOC(mProgram, "uSolidOpt"), studioIntensity, matcapFlip ? 1.0f : 0.0f,
                  solidShadows ? std::clamp(solidShadowIntensity, 0.0f, 1.0f) : 0.0f, 0.0f);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uNear"), nearPlane);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uFar"), farPlane);
      glActiveTexture(GL_TEXTURE1);
      glBindTexture(GL_TEXTURE_2D, shadowsActive ? mShadowTex : DummyShadowTexture());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uShadowMap"), 1);
      {
         static GLuint sRawDepth = 0;   // reads the shadow map without the depth compare
         if (sRawDepth == 0)
         {
            glGenSamplers(1, &sRawDepth);
            glSamplerParameteri(sRawDepth, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glSamplerParameteri(sRawDepth, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glSamplerParameteri(sRawDepth, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glSamplerParameteri(sRawDepth, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glSamplerParameteri(sRawDepth, GL_TEXTURE_COMPARE_MODE, GL_NONE);
         }
         glActiveTexture(GL_TEXTURE15);
         glBindTexture(GL_TEXTURE_2D, shadowsActive ? mShadowTex : DummyShadowTexture());
         glBindSampler(15, sRawDepth);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uShadowDepth"), 15);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uPenumbraScale"), shadowsActive ? penumbraScale : 0.0f);
      }
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uShadowsOn"), shadowsActive ? 1 : 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uShadowBias"), shadowBiasDepth);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uShadowSoftness"),
                  shadowKernel);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uShadowLight"), ci);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uShadowStrength"), shadowStrength);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uShadowTexel"),
                  mShadowSize > 0 ? 1.0f / (float)mShadowSize : 0.0f);
      glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uLightViewProj"), 1, GL_FALSE,
                         mLightViewProj.m);
      glActiveTexture(GL_TEXTURE0);

      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uEnvSky"), 1, envSky);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uEnvHorizon"), 1, envHorizon);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uEnvGround"), 1, envGround);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uEnvIntensity"), envIntensity * envHdriIntensity);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uHasEnvMap"), hasEnvMap ? 1 : 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uEnvRotation"), envRotationRad);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uEnvMaxLod"), envMaxLod);
      glActiveTexture(GL_TEXTURE6);
      glBindTexture(GL_TEXTURE_2D, hasEnvMap ? envTex : DummyEnvTexture());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uEnvMap"), 6);
      glActiveTexture(GL_TEXTURE0);
   }

   // Point-cloud slots draw an instanced unit quad, billboarded against the
   // camera in the vertex shader (uIsSprite), instead of geometry[]'s
   // triangles - a cloud wins over triangles when a source offers both.
   // Shares the mesh path's instance-buffer layout (aInstance /
   // aInstanceColor) so it needs no new GPU upload machinery, just a
   // different way of filling that buffer.
   auto useProgram = [&](unsigned int program)
   {
      if (program != mProgram)
      {
         mProgram = program;
         glUseProgram(mProgram);
      }
   };

   auto drawCloudSlot = [&](int i, IGeometrySource* cloud)
   {
      // Round sprites discard their corners.
      useProgram(mProgramFull);
      const GpuPoints* gpuPoints = cloud->GetGpuPoints();
      GpuMesh& gpu = mGpu[i];

      const bool sourceChanged = gpu.source != (const void*)cloud;
      if (gpu.vao == 0)
      {
         glGenVertexArrays(1, &gpu.vao);
         glGenBuffers(1, &gpu.vbo);
         glGenBuffers(1, &gpu.ibo);
      }
      glBindVertexArray(gpu.vao);

      if (sourceChanged)
      {
         gpu.meshRevision = 0;
         gpu.instanceRevision = 0;
         gpu.instanceColorRevision = 0;
         gpu.instanceGroupMatrix = Mat4::Identity();
         gpu.source = cloud;

         struct SpriteVertex { float px, py, pz, nx, ny, nz, u, v; };
         static const SpriteVertex kQuad[4] = {
            { -1, -1, 0,  0, 0, 1,  0, 0 },
            {  1, -1, 0,  0, 0, 1,  1, 0 },
            {  1,  1, 0,  0, 0, 1,  1, 1 },
            { -1,  1, 0,  0, 0, 1,  0, 1 },
         };
         static const unsigned int kQuadIdx[6] = { 0, 1, 2, 0, 2, 3 };
         glBindBuffer(GL_ARRAY_BUFFER, gpu.vbo);
         glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
         Bench::GpuMem::RecordBuffer(gpu.vbo, Bench::GpuMemCategory::MeshBuffers, sizeof(kQuad), "CloudQuadVbo");
         glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpu.ibo);
         glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(kQuadIdx), kQuadIdx, GL_STATIC_DRAW);
         Bench::GpuMem::RecordBuffer(gpu.ibo, Bench::GpuMemCategory::MeshBuffers, sizeof(kQuadIdx), "CloudQuadIbo");
         glEnableVertexAttribArray(0);
         glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), (void*)0);
         glEnableVertexAttribArray(1);
         glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), (void*)(3 * sizeof(float)));
         glEnableVertexAttribArray(2);
         glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), (void*)(6 * sizeof(float)));
         gpu.indexCount = 6;
      }

      // A pure cloud source (Particle System) reports Identity() here - its
      // particles already simulate in world space. A dual source (Mesh to
      // Points, Image to Points) samples in its mesh's local space, same as
      // GetMesh(), so its model matrix still has to be applied.
      const Mat4 model = cloud->GetModelMatrix();
      const Material material = cloud->GetMaterial();
      const unsigned int surface = cloud->GetSurfaceTexture();

      // A billboard has no orientation of its own to carry the rest of the
      // matrix, so only a uniform-ish scale - the length of the model's
      // own X basis vector - survives a Scale node upstream.
      const float scaleX = std::sqrt(model.m[0]*model.m[0] + model.m[1]*model.m[1] + model.m[2]*model.m[2]);
      // p.scale is a relative multiplier (see IGeometrySource::PointBaseSize),
      // not a world-space size - without this, Image to Points' default
      // p.scale=1.0 draws a sprite ~100x too large next to its own
      // mini-viewport, and at higher density/pointSize can push the total
      // shaded fill far enough to trip Windows' GPU watchdog (TDR).
      const float baseSize = cloud->PointBaseSize();
      static const double kSampleMultiplier[4] = { 1.0, 2.0, 4.0, 8.0 };
      const double sampleMult = kSampleMultiplier[std::max(0, std::min(3, samples))];

      // Defensive backstop, independent of the units fix above: estimate
      // total shaded fragments this cloud will cost (instance count x
      // screen-space sprite area x MSAA samples) and, if it blows past a
      // budget, shrink the sprite radius rather than dropping instances -
      // a visibly-small cloud beats a cloud that silently has fewer points
      // than it actually contains. Windows has no equivalent of macOS's
      // soft stall here: its GPU watchdog (TDR) hard-resets the driver
      // (and the process with it) after ~2s of an unresponsive frame.
      auto fillClamp = [&](size_t pointCount)
      {
         const float kDeg2Rad = 3.14159265358979323846f / 180.0f;
         const float visibleHeight = 2.0f * camDistance * std::tan(fov * 0.5f * kDeg2Rad);
         const float pixelsPerUnit = visibleHeight > 1e-6f ? (float)mHeight / visibleHeight : 0.0f;
         const float spriteRadiusPixels = baseSize * scaleX * pixelsPerUnit;
         const double perSpriteArea = 4.0 * (double)spriteRadiusPixels * (double)spriteRadiusPixels;
         const double estimatedFill = (double)pointCount * perSpriteArea * sampleMult;
         const double kFillBudget = 5.0e8; // shaded samples/frame; the TDR-triggering case in the brief was ~2.5e10
         float clampScale = 1.0f;
         if (estimatedFill > kFillBudget && perSpriteArea > 0.0)
         {
            clampScale = (float)std::sqrt(kFillBudget / estimatedFill);
            if (std::fabs(clampScale - mLastFillClamp) > 0.01f * std::max(clampScale, 1e-3f))
            {
               fprintf(stderr,
                       "Render3D: point cloud sprite fill ~%.3g px/frame (budget %.3g) - "
                       "clamping sprite radius by %.4fx to stay under it\n",
                       estimatedFill, kFillBudget, clampScale);
            }
         }
         mLastFillClamp = clampScale;
         return clampScale;
      };

      // GPU points (core/GpuPoints.h): nothing to build or upload, the vertex
      // shader reads each sprite from the source's textures by instance index.
      // Same sizing, clamp and material as the CPU branch below.
      const bool gpuDraw = gpuPoints != nullptr && gpuPoints->count > 0 && gpuPoints->posTex != 0 &&
                           gpuPoints->colorTex != 0 && gpuPoints->texW > 0;
      float gpuSizeScale = 0.0f;
      Mat4 gpuPointModel = Mat4::Identity();
      if (gpuPoints != nullptr)
      {
         if (gpu.instanceAttribsOn)
         {
            // The sprites come from textures; per-instance arrays left on
            // here would be read past their end. Forget the CPU upload too,
            // so falling back to it later rebuilds rather than reusing it.
            for (int col = 0; col < 4; col++)
            {
               glDisableVertexAttribArray(3 + col);
               glVertexAttribDivisor(3 + col, 0);
            }
            glDisableVertexAttribArray(7);
            glVertexAttribDivisor(7, 0);
            gpu.instanceAttribsOn = false;
         }
         gpu.instanceRevision = 0;
         gpu.instanceColorRevision = 0;
         gpu.instanceCount = 0;
         gpu.hasBounds = false;
         if (!gpuDraw)
            return;

         const size_t live = gpuPoints->liveCount >= 0 ? (size_t)gpuPoints->liveCount : (size_t)gpuPoints->count;
         gpuSizeScale = scaleX * fillClamp(live);
         gpuPointModel = Mat4::Multiply(model, gpuPoints->pointMatrix);

         // World bounds for SceneBounds: the point-space box through the
         // full matrix, grown by the largest sprite radius.
         if (gpuPoints->hasBounds)
         {
            gpu.lo[0] = gpu.lo[1] = gpu.lo[2] = 1e30f;
            gpu.hi[0] = gpu.hi[1] = gpu.hi[2] = -1e30f;
            const float r = gpuPoints->maxHalfSize * gpuSizeScale;
            for (int corner = 0; corner < 8; corner++)
            {
               const float c[3] = {
                  (corner & 1) ? gpuPoints->hi[0] : gpuPoints->lo[0],
                  (corner & 2) ? gpuPoints->hi[1] : gpuPoints->lo[1],
                  (corner & 4) ? gpuPoints->hi[2] : gpuPoints->lo[2]
               };
               for (int k = 0; k < 3; k++)
               {
                  const float w = gpuPointModel.m[k] * c[0] + gpuPointModel.m[4 + k] * c[1] +
                                  gpuPointModel.m[8 + k] * c[2] + gpuPointModel.m[12 + k];
                  gpu.lo[k] = std::min(gpu.lo[k], w - r);
                  gpu.hi[k] = std::max(gpu.hi[k], w + r);
               }
            }
            gpu.hasBounds = true;
         }
         gpu.instanceCount = gpuPoints->count;
      }

      const unsigned long long revision = gpuDraw ? 0 : cloud->PointCloudRevision();
      if (!gpuDraw && (gpu.instanceRevision != revision || !(gpu.instanceGroupMatrix == model)))
      {
         const std::vector<Particle>& points = *cloud->GetPointCloud();
         const float clampScale = fillClamp(points.size());

         std::vector<Mat4> xforms;
         std::vector<float> colors;
         xforms.reserve(points.size());
         colors.reserve(points.size() * 3);
         for (const Particle& p : points)
         {
            if (!p.alive)
               continue;
            const float wx = model.m[0]*p.px + model.m[4]*p.py + model.m[8]*p.pz + model.m[12];
            const float wy = model.m[1]*p.px + model.m[5]*p.py + model.m[9]*p.pz + model.m[13];
            const float wz = model.m[2]*p.px + model.m[6]*p.py + model.m[10]*p.pz + model.m[14];
            const float s = p.scale * baseSize * scaleX * clampScale;
            Mat4 xm;
            xm.m[0] = s; xm.m[5] = s; xm.m[10] = s;
            xm.m[12] = wx; xm.m[13] = wy; xm.m[14] = wz;
            xm.m[15] = 1.0f;
            xforms.push_back(xm);
            colors.push_back(p.r); colors.push_back(p.g); colors.push_back(p.b);
         }

         if (gpu.instanceVbo == 0)
            glGenBuffers(1, &gpu.instanceVbo);
         glBindBuffer(GL_ARRAY_BUFFER, gpu.instanceVbo);
         glBufferData(GL_ARRAY_BUFFER, xforms.size() * sizeof(Mat4), xforms.data(), GL_DYNAMIC_DRAW);
         gpu.instanceVboBytes = xforms.size() * sizeof(Mat4);
         Bench::GpuMem::RecordBuffer(gpu.instanceVbo, Bench::GpuMemCategory::InstanceBuffers, xforms.size() * sizeof(Mat4), "CloudInstanceVbo");
         for (int col = 0; col < 4; col++)
         {
            const unsigned int loc = 3 + col;
            glEnableVertexAttribArray(loc);
            glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, sizeof(Mat4),
                                  (void*)(size_t)(col * 4 * sizeof(float)));
            glVertexAttribDivisor(loc, 1);
         }
         if (gpu.instanceColorVbo == 0)
            glGenBuffers(1, &gpu.instanceColorVbo);
         glBindBuffer(GL_ARRAY_BUFFER, gpu.instanceColorVbo);
         glBufferData(GL_ARRAY_BUFFER, colors.size() * sizeof(float), colors.data(), GL_DYNAMIC_DRAW);
         gpu.instanceColorVboBytes = colors.size() * sizeof(float);
         Bench::GpuMem::RecordBuffer(gpu.instanceColorVbo, Bench::GpuMemCategory::InstanceBuffers, colors.size() * sizeof(float), "CloudInstanceColor");
         glEnableVertexAttribArray(7);
         glVertexAttribPointer(7, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
         glVertexAttribDivisor(7, 1);

         gpu.instanceCount = (int)xforms.size();
         gpu.instanceAttribsOn = true;
         gpu.instanceColored = true;
         gpu.instanceRevision = revision;
         gpu.instanceGroupMatrix = model;

         // Bounds for shadow-volume fitting (SceneBounds), expanded by each
         // sprite's radius - computed here, the one place the points are
         // already being walked. Already world-space, so SceneBounds must
         // not push these through a model matrix a second time.
         gpu.lo[0] = gpu.lo[1] = gpu.lo[2] = 1e30f;
         gpu.hi[0] = gpu.hi[1] = gpu.hi[2] = -1e30f;
         for (const Mat4& x : xforms)
         {
            const float px = x.m[12], py = x.m[13], pz = x.m[14];
            const float r = x.m[0];
            gpu.lo[0] = std::min(gpu.lo[0], px - r); gpu.hi[0] = std::max(gpu.hi[0], px + r);
            gpu.lo[1] = std::min(gpu.lo[1], py - r); gpu.hi[1] = std::max(gpu.hi[1], py + r);
            gpu.lo[2] = std::min(gpu.lo[2], pz - r); gpu.hi[2] = std::max(gpu.hi[2], pz + r);
         }
         gpu.hasBounds = !xforms.empty() && gpu.lo[0] <= gpu.hi[0];
         mLastUploads++;
      }

      if (gpu.instanceCount == 0)
         return;

      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, surface != 0 ? surface : WhiteTexture());
      if (surface != 0)
         PrepareSurfaceTexture(SurfaceWrapMode(cloud), surface, cloud->SurfaceTextureRevision());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uTexture"), 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uHasTexture"), surface != 0 ? 1 : 0);
      // Per-channel material maps (roughness/metallic/normal/ao) don't apply
      // to a swatch-less billboard; explicitly off rather than left however
      // the previous slot's draw call last set them.
      static const char* kHasUniform[] = { "", "uHasRoughnessMap", "uHasMetallicMap",
                                           "uHasNormalMap", "uHasAoMap", "uHasEmissionMap",
                                           "uHasClearcoatMap", "uHasSheenMap",
                                              "uHasOpacityMap", "uHasTransmissionMap", "uHasSpecularMap" };
      for (int map = kMapRoughness; map < kMapCount; map++)
         glUniform1i(GLUtil::UniformLoc(mProgram, kHasUniform[map]), 0);

      glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uModel"), 1, GL_FALSE, Mat4::Identity().m);
      if (MotionActive())
         glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uMotionDelta"), 1, GL_FALSE, MotionDelta(cloud, model).m);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uLightMask"), (int)cloud->LightMask());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uObjectIndex"), cloud->PassIndex());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uDrawSlot"), i + 1);
      { float oc[3]; cloud->ObjectColor(oc); glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uObjectColor"), 1, oc); }
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uDrawRandom"), std::fmod((float)i * 0.618034f, 1.0f));
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uInstanced"), 1);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uInstanceColored"), 1);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uIsSprite"), 1);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uGpuPoints"), gpuDraw ? 1 : 0);
      if (gpuDraw)
      {
         // Units 11/12: above every unit the material maps, env and shadow
         // use (0-10), inside GL 3.3's guaranteed 16 vertex-shader units.
         glActiveTexture(GL_TEXTURE11);
         glBindTexture(GL_TEXTURE_2D, gpuPoints->posTex);
         glActiveTexture(GL_TEXTURE12);
         glBindTexture(GL_TEXTURE_2D, gpuPoints->colorTex);
         glActiveTexture(GL_TEXTURE0);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uPointPos"), 11);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uPointColor"), 12);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uPointTexW"), gpuPoints->texW);
         glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uPointModel"), 1, GL_FALSE, gpuPointModel.m);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uPointSizeScale"), gpuSizeScale);
      }
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uBaseColor"), 1, material.color);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uFldProgram"), (float)material.fieldProgram);
      glUniform4fv(INFINITE_UNIFORM_LOC(mProgram, "uFldPrm"), 4, material.fieldParams);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMetallic"), material.metallic);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uRoughness"), material.roughness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uOpacity"), material.opacity);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uShading"), material.shading);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uEmissionColor"), 1, material.emissionColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uEmission"), material.emission);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIor"), material.ior);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSpecular"), material.specular);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uClearcoat"), material.clearcoat);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uClearcoatRoughness"), material.clearcoatRoughness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSubsurface"), material.subsurface);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uSubsurfaceColor"), 1, material.subsurfaceColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSubsurfaceRadius"), material.subsurfaceRadius);
      SetSssUniforms(mProgram, material);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSheen"), material.sheen);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uSheenColor"), 1, material.sheenColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSheenRoughness"), material.sheenRoughness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSheenDir"), material.sheenDirection);
      SetHairUniforms(mProgram, material);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIridescence"), material.iridescence);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIridescenceIor"), material.iridescenceIor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIridescenceThickness"), material.iridescenceThickness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uAnisotropy"), material.anisotropy);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uAnisotropyRotation"), material.anisotropyRotation);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uDispersion"), 0.0f);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uAlphaCutoff"), material.alphaCutoff);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uTextureAlpha"), material.textureAlpha ? 1 : 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uTransmission"), 0.0f);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uTransmissionRoughness"), 0.0f);

      glDrawElementsInstanced(GL_TRIANGLES, gpu.indexCount, GL_UNSIGNED_INT,
                              nullptr, (GLsizei)gpu.instanceCount);
      mLastTriangles += (size_t)(gpu.indexCount / 3) * (size_t)gpu.instanceCount;
      mLastDrawCalls++;

      if (surface != 0)
      {
         glActiveTexture(GL_TEXTURE0);
         glBindTexture(GL_TEXTURE_2D, surface);
         RestoreSurfaceTexture();
      }
   };

   // Drawing one slot is factored into a lambda so it can be called for the
   // opaque pass and, when anything in the scene is transmissive, again for
   // the transmissive pass below - see the two-pass driver after this lambda.
   auto drawSlot = [&](int i)
   {
      IGeometrySource* source = mDraw[i];
      if (source == nullptr)
         return;

      // A source with both a mesh and a point cloud (Mesh to Points, Image
      // to Points) draws as sprites, not triangles - the cloud wins.
      if (IsCloudSource(source))
      {
         drawCloudSlot(i, source);
         return;
      }
      {
         // Blended, cutout and transmissive draws keep the full program; the
         // rest never discard, so they take the variant without discard and
         // the GPU may skip their hidden fragments.
         const Material m = source->GetMaterial();
         const bool opaque = m.alphaCutoff <= 0.0f && m.opacity >= 0.999f && !m.textureAlpha && !m.opacityMapped &&
                             m.transmission <= 0.001f;
         const bool variant = opaque && mProgramOpaque != 0 && sOpaqueVariantEnabled;
         useProgram(variant ? mProgramOpaque : mProgramFull);
         sOpaqueVariantDraws += variant ? 1 : 0;
      }
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uIsSprite"), 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uGpuPoints"), 0);

      const Mesh& mesh = source->GetMesh();
      // HasGeometry(), not Empty(): a vertices-only mesh (Points to
      // Vertices' output, indices empty) has nothing to draw as triangles
      // but is still drawn below as GL_POINTS.
      if (!mesh.HasGeometry())
         return;

      GpuMesh& gpu = mGpu[i];
      if (gpu.vao == 0)
      {
         glGenVertexArrays(1, &gpu.vao);
         glGenBuffers(1, &gpu.vbo);
         glGenBuffers(1, &gpu.ibo);
      }
      glBindVertexArray(gpu.vao);

      // A slot that swapped to a different node re-uploads even if the stamps
      // happen to line up, and drops any instancing state the old source left.
      const bool sourceChanged = gpu.source != (const void*)source;
      if (sourceChanged)
      {
         gpu.meshRevision = 0;
         gpu.instanceRevision = 0;
         gpu.instanceColorRevision = 0;
         gpu.instanceGroupMatrix = Mat4::Identity();
         gpu.source = source;
      }

      const unsigned long long revision = source->MeshRevision();
      const Field::MaterialProgramEntry* wearProg = Field::FindMaterialProgram(source->GetMaterial().fieldProgram);
      const bool wantWear = wearProg != nullptr && (wearProg->usesWear || wearProg->usesAttr) && !mesh.vertices.empty();
      if (gpu.meshRevision != revision || gpu.hasWear != wantWear)
      {
         glBindBuffer(GL_ARRAY_BUFFER, gpu.vbo);
         glBufferData(GL_ARRAY_BUFFER, mesh.vertices.size() * sizeof(Vertex),
                      mesh.vertices.data(), GL_STATIC_DRAW);
         Bench::GpuMem::RecordBuffer(gpu.vbo, Bench::GpuMemCategory::MeshBuffers, mesh.vertices.size() * sizeof(Vertex), "Render3D_MeshVbo");
         // The element binding is captured by the VAO, so it survives the frame.
         glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpu.ibo);
         glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.indices.size() * sizeof(unsigned int),
                      mesh.indices.data(), GL_STATIC_DRAW);
         Bench::GpuMem::RecordBuffer(gpu.ibo, Bench::GpuMemCategory::MeshBuffers, mesh.indices.size() * sizeof(unsigned int), "Render3D_MeshIbo");

         glEnableVertexAttribArray(0);
         glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
         glEnableVertexAttribArray(1);
         glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(3 * sizeof(float)));
         glEnableVertexAttribArray(2);
         glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(6 * sizeof(float)));

         // Location 8: per-vertex colour, uploaded only when the mesh actually
         // carries one - a mesh with no Set Color upstream disables the attrib
         // array instead, and the shader falls back to vec3(1.0) via
         // uHasVertexColor rather than paying for a buffer of ones.
         gpu.hasVertexColor = mesh.HasVertexColor();
         if (gpu.hasVertexColor)
         {
            if (gpu.vertexColorVbo == 0)
               glGenBuffers(1, &gpu.vertexColorVbo);
            glBindBuffer(GL_ARRAY_BUFFER, gpu.vertexColorVbo);
            glBufferData(GL_ARRAY_BUFFER, mesh.vertexColor.size() * sizeof(float),
                         mesh.vertexColor.data(), GL_STATIC_DRAW);
            Bench::GpuMem::RecordBuffer(gpu.vertexColorVbo, Bench::GpuMemCategory::MeshBuffers, mesh.vertexColor.size() * sizeof(float), "Render3D_VertexColor");
            glEnableVertexAttribArray(8);
            glVertexAttribPointer(8, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
         }
         else
         {
            glDisableVertexAttribArray(8);
         }
         // Location 9: curvature, cavity (row 4.4) and attr (row 3.3), only for a material program that reads them.
         gpu.hasWear = wantWear;
         if (wantWear)
         {
            const std::vector<float> wear = MeshWear::Stream(&mesh.vertices[0].px, sizeof(Vertex) / sizeof(float), mesh.vertices.size(),
                                                             mesh.indices.data(), mesh.indices.size(), wearProg->usesWear, mesh.vertexMask);
            if (gpu.wearVbo == 0)
               glGenBuffers(1, &gpu.wearVbo);
            glBindBuffer(GL_ARRAY_BUFFER, gpu.wearVbo);
            glBufferData(GL_ARRAY_BUFFER, wear.size() * sizeof(float), wear.data(), GL_STATIC_DRAW);
            Bench::GpuMem::RecordBuffer(gpu.wearVbo, Bench::GpuMemCategory::MeshBuffers, wear.size() * sizeof(float), "Render3D_Wear");
            glEnableVertexAttribArray(9);
            glVertexAttribPointer(9, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
         }
         else
         {
            glDisableVertexAttribArray(9);
         }

         // Bounds computed here rather than per frame: this is the one place
         // the vertices are already being walked.
         gpu.lo[0] = gpu.lo[1] = gpu.lo[2] = 1e30f;
         gpu.hi[0] = gpu.hi[1] = gpu.hi[2] = -1e30f;
         for (const Vertex& v : mesh.vertices)
         {
            const float p[3] = { v.px, v.py, v.pz };
            for (int k = 0; k < 3; k++)
            {
               if (!std::isfinite(p[k]))
                  continue;
               gpu.lo[k] = std::min(gpu.lo[k], p[k]);
               gpu.hi[k] = std::max(gpu.hi[k], p[k]);
            }
         }
         gpu.hasBounds = gpu.lo[0] <= gpu.hi[0];

         gpu.meshRevision = revision;
         gpu.indexCount = (int)mesh.indices.size();
         gpu.vertexCount = (int)mesh.vertices.size();
         mLastUploads++;
      }

      const Mat4 model = source->GetModelMatrix();
      float normalMatrix[9];
      model.NormalMatrix(normalMatrix);

      const Material material = source->GetMaterial();

      const unsigned int surface = source->GetSurfaceTexture();
      const GLenum wrapMode = SurfaceWrapMode(source);
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, surface != 0 ? surface : WhiteTexture());
      if (surface != 0)
         PrepareSurfaceTexture(wrapMode, surface, source->SurfaceTextureRevision());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uTexture"), 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uHasTexture"), surface != 0 ? 1 : 0);

      // The remaining material channels. Units 0 and 1 are taken by albedo and
      // the shadow map, so these start at 2, and units 6 & 7 by env and sceneColor.
      // Same wrap mode as albedo - a user tiling roughness/normal/etc. needs
      // the other channels to repeat/mirror in lockstep, not just the swatch.
      {
         static const int kMapUnit[] = { 0, 2, 3, 4, 5, 8, 9, 10, 13, 14, 15 };
         static const char* kMapUniform[] = { "uTexture", "uRoughnessMap", "uMetallicMap",
                                              "uNormalMap", "uAoMap", "uEmissionMap",
                                              "uClearcoatMap", "uSheenMap",
                                              "uOpacityMap", "uTransmissionMap", "uSpecularMap" };
         static const char* kHasUniform[] = { "uHasTexture", "uHasRoughnessMap", "uHasMetallicMap",
                                              "uHasNormalMap", "uHasAoMap", "uHasEmissionMap",
                                              "uHasClearcoatMap", "uHasSheenMap",
                                              "uHasOpacityMap", "uHasTransmissionMap", "uHasSpecularMap" };
         for (int map = kMapRoughness; map < kMapCount; map++)
         {
            const unsigned int tex = source->GetMaterialTexture(map);
            const int unit = kMapUnit[map];
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, tex != 0 ? tex : WhiteTexture());
            if (tex != 0)
            {
               // Mips + trilinear, as the albedo: a far map averages instead of aliasing. One level sharper than
               // the footprint, since the reference keeps fine map detail the exact level would blur (measured).
               PrepareSurfaceTexture(wrapMode, tex); // maps carry no content stamp: once per pass
               glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -1.0f);
            }
            else if (tex != 0)
            {
               glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapMode);
               glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapMode);
            }
            glUniform1i(GLUtil::UniformLoc(mProgram, kMapUniform[map]), unit);
            glUniform1i(GLUtil::UniformLoc(mProgram, kHasUniform[map]), tex != 0 ? 1 : 0);
         }
         // Row 2.4: a field image takes its borrowed unit (clearcoat, sheen, transmission, AO maps give way).
         static const int kFldImgMap[4] = { kMapClearcoat, kMapSheen, kMapTransmission, kMapAmbientOcclusion };
         for (int k = 0; k < 4; k++)
         {
            if (material.fieldImage[k] == 0) continue;
            glActiveTexture(GL_TEXTURE0 + kMapUnit[kFldImgMap[k]]);
            glBindTexture(GL_TEXTURE_2D, material.fieldImage[k]);
            PrepareSurfaceTexture(GL_REPEAT, material.fieldImage[k]);
            glUniform1i(GLUtil::UniformLoc(mProgram, kHasUniform[kFldImgMap[k]]), 0);
         }
         glActiveTexture(GL_TEXTURE0);
      }
      {
         const Material mat = source->GetMaterial();
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uNormalStrength"), mat.normalStrength);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uNormalBump"), mat.normalBump);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uDetailScale"), mat.detailScale);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uDetailStrength"), mat.detailStrength);
      }

      {
         const MappingTransform mapping = source->GetMappingTransform();
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uMapSpace"), mapping.space);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uMapTranslate"), 1, mapping.translate);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uMapRotate"), 1, mapping.rotate);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uMapScale"), 1, mapping.scale);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uTriplanarBlend"), mapping.triplanarBlend);
         glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uBreakup"), mapping.breakup);
         // Object-space bounds computed at upload time, so Generated coordinates
         // normalise into this mesh's own box rather than a hardcoded -1..1.
         static const float kFallbackLo[3] = { -1.0f, -1.0f, -1.0f };
         static const float kFallbackHi[3] = { 1.0f, 1.0f, 1.0f };
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uObjLo"), 1,
                      gpu.hasBounds ? gpu.lo : kFallbackLo);
         glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uObjHi"), 1,
                      gpu.hasBounds ? gpu.hi : kFallbackHi);
      }

      // Instanced sources upload a transform per copy and draw them all at
      // once; ten thousand instances stay a single draw call.
      auto* instancer = FindInstancer(source);
      const GpuPoints* gpuInstances = GpuInstancesFor(source, instancer, material);
      const bool instanced = instancer != nullptr &&
                             (gpuInstances != nullptr || instancer->InstanceCount() > 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uInstanced"), instanced ? 1 : 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uGpuPoints"), gpuInstances != nullptr ? 1 : 0);
      if (gpuInstances != nullptr)
      {
         // The copies come from the point textures; the per-instance
         // attributes go off (they would read as constants) and the next CPU
         // upload is forced by instanceAttribsOn.
         if (gpu.instanceAttribsOn)
         {
            for (int col = 0; col < 4; col++)
            {
               glDisableVertexAttribArray(3 + col);
               glVertexAttribDivisor(3 + col, 0);
            }
            glDisableVertexAttribArray(7);
            glVertexAttribDivisor(7, 0);
            gpu.instanceAttribsOn = false;
         }
         BindGpuInstances(mProgram, *gpuInstances, *instancer, source->GetInstanceGroupMatrix());
         gpu.instanceCount = gpuInstances->count;
         gpu.instanceColored = true;
         sGpuInstanceDraws++;
      }
      else if (instanced)
      {
         if (gpu.instanceVbo == 0)
            glGenBuffers(1, &gpu.instanceVbo);

         const unsigned long long instanceRevision = instancer->InstanceRevision();
         // A wrapping Transform node's move/rotate/scale (see
         // GeometryOpNode::GetInstanceGroupMatrix) doesn't bump the instancer's
         // own revision, since it never touches the instancer - so it has to be
         // compared on its own to catch a param edit with no other change.
         const Mat4 groupMatrix = source->GetInstanceGroupMatrix();
         // Blended copies of one mesh are drawn in a single call with depth writes off (the translucent pass), so
         // they composite in buffer order: unsorted, a near plane drawn first is painted over by the ones behind it.
         // Same test as isTranslucentMesh below.
         const bool sortInstances = (material.opacity < 0.999f || material.textureAlpha || material.opacityMapped) &&
                                    material.transmission <= 0.001f;
         const bool eyeMoved = gpu.instanceSortEye[0] != eye[0] || gpu.instanceSortEye[1] != eye[1] ||
                               gpu.instanceSortEye[2] != eye[2];
         if (gpu.instanceRevision != instanceRevision || !gpu.instanceAttribsOn ||
             !(gpu.instanceGroupMatrix == groupMatrix) || gpu.instanceOverrideRevision != revision ||
             sortInstances != gpu.instanceSorted || (sortInstances && eyeMoved))
         {
            const std::vector<Mat4>& xforms = ResolveInstanceTransforms(source, instancer);
            std::vector<Mat4> composed;
            const std::vector<Mat4>* uploadXforms = &xforms;
            if (!(groupMatrix == Mat4::Identity()))
            {
               composed.reserve(xforms.size());
               for (const Mat4& x : xforms)
                  composed.push_back(Mat4::Multiply(groupMatrix, x));
               uploadXforms = &composed;
            }
            const std::vector<float>& srcColors = instancer->InstanceColors();
            std::vector<Mat4> sorted;
            std::vector<float> sortedColors;
            const bool colorsPerInstance = srcColors.size() == uploadXforms->size() * 3;
            if (sortInstances && uploadXforms->size() > 1)
            {
               // Distance from the eye to each copy's bounds centre, farthest first.
               const float c[3] = { gpu.hasBounds ? 0.5f * (gpu.lo[0] + gpu.hi[0]) : 0.0f,
                                    gpu.hasBounds ? 0.5f * (gpu.lo[1] + gpu.hi[1]) : 0.0f,
                                    gpu.hasBounds ? 0.5f * (gpu.lo[2] + gpu.hi[2]) : 0.0f };
               const std::vector<Mat4>& in = *uploadXforms;
               std::vector<std::pair<float, unsigned>> order(in.size());
               for (size_t k = 0; k < in.size(); k++)
               {
                  const float* m = in[k].m;
                  float d2 = 0.0f;
                  for (int a = 0; a < 3; a++)
                  {
                     const float w = m[a] * c[0] + m[4 + a] * c[1] + m[8 + a] * c[2] + m[12 + a] - eye[a];
                     d2 += w * w;
                  }
                  order[k] = { d2, (unsigned)k };
               }
               std::stable_sort(order.begin(), order.end(),
                                [](const auto& a, const auto& b) { return a.first > b.first; });
               sorted.reserve(in.size());
               for (const auto& o : order)
                  sorted.push_back(in[o.second]);
               if (colorsPerInstance)
               {
                  sortedColors.resize(srcColors.size());
                  for (size_t k = 0; k < order.size(); k++)
                  {
                     const size_t srcBase = (size_t)order[k].second * 3;
                     const size_t dstBase = k * 3;
                     sortedColors[dstBase + 0] = srcColors[srcBase + 0];
                     sortedColors[dstBase + 1] = srcColors[srcBase + 1];
                     sortedColors[dstBase + 2] = srcColors[srcBase + 2];
                  }
               }
               uploadXforms = &sorted;
            }
            const bool sortDirty = sortInstances != gpu.instanceSorted || (sortInstances && eyeMoved);
            gpu.instanceSorted = sortInstances;
            gpu.instanceSortEye[0] = eye[0];
            gpu.instanceSortEye[1] = eye[1];
            gpu.instanceSortEye[2] = eye[2];
            glBindBuffer(GL_ARRAY_BUFFER, gpu.instanceVbo);
            const size_t xformBytes = uploadXforms->size() * sizeof(Mat4);
            const bool rebindXformAttribs = !gpu.instanceAttribsOn || gpu.instanceVboBytes != xformBytes;
            if (xformBytes == gpu.instanceVboBytes && xformBytes > 0)
               glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)xformBytes, uploadXforms->data());
            else
            {
               glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)xformBytes, uploadXforms->data(), GL_DYNAMIC_DRAW);
               gpu.instanceVboBytes = xformBytes;
            }
            Bench::GpuMem::RecordBuffer(gpu.instanceVbo, Bench::GpuMemCategory::InstanceBuffers, xformBytes, "Render3D_InstanceVbo");
            if (rebindXformAttribs)
            {
               // a mat4 attribute is four consecutive vec4 slots
               for (int col = 0; col < 4; col++)
               {
                  const unsigned int loc = 3 + col;
                  glEnableVertexAttribArray(loc);
                  glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, sizeof(Mat4),
                                        (void*)(size_t)(col * 4 * sizeof(float)));
                  glVertexAttribDivisor(loc, 1);
               }
            }
            // Per-instance colours travel in their own buffer rather than being
            // packed into the transform, so the common case - instances sharing
            // one material - uploads nothing extra at all.
            const std::vector<float>& colors = (!sorted.empty() && colorsPerInstance) ? sortedColors : srcColors;
            const unsigned long long colorRevision = instancer->InstanceColorRevision();
            if (!colors.empty())
            {
               const bool colorDirty = colorRevision != gpu.instanceColorRevision || !gpu.instanceAttribsOn ||
                                       sortDirty || gpu.instanceColorVbo == 0;
               if (colorDirty)
               {
                  if (gpu.instanceColorVbo == 0)
                     glGenBuffers(1, &gpu.instanceColorVbo);
                  glBindBuffer(GL_ARRAY_BUFFER, gpu.instanceColorVbo);
                  const size_t colorBytes = colors.size() * sizeof(float);
                  const bool rebindColorAttribs = !gpu.instanceAttribsOn || gpu.instanceColorVboBytes != colorBytes;
                  if (colorBytes == gpu.instanceColorVboBytes && colorBytes > 0)
                     glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)colorBytes, colors.data());
                  else
                  {
                     glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)colorBytes, colors.data(), GL_DYNAMIC_DRAW);
                     gpu.instanceColorVboBytes = colorBytes;
                  }
                  Bench::GpuMem::RecordBuffer(gpu.instanceColorVbo, Bench::GpuMemCategory::InstanceBuffers, colorBytes, "Render3D_InstanceColor");
                  if (rebindColorAttribs)
                  {
                     glEnableVertexAttribArray(7);
                     glVertexAttribPointer(7, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
                     glVertexAttribDivisor(7, 1);
                  }
                  gpu.instanceColorRevision = colorRevision;
               }
            }
            else
            {
               glDisableVertexAttribArray(7);
               glVertexAttribDivisor(7, 0);
               gpu.instanceColorRevision = 0;
            }
            gpu.instanceColored = !colors.empty();

            gpu.instanceRevision = instanceRevision;
            gpu.instanceGroupMatrix = groupMatrix;
            gpu.instanceOverrideRevision = revision;
            gpu.instanceCount = (int)xforms.size();
            gpu.instanceAttribsOn = true;
            mLastUploads++;
         }
      }
      else if (gpu.instanceAttribsOn)
      {
         // Only on the transition; these are VAO state and persist otherwise.
         for (int col = 0; col < 4; col++)
         {
            glDisableVertexAttribArray(3 + col);
            glVertexAttribDivisor(3 + col, 0);
         }
         glDisableVertexAttribArray(7);
         glVertexAttribDivisor(7, 0);
         gpu.instanceAttribsOn = false;
         gpu.instanceColored = false;
      }
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uInstanceColored"),
                  (instanced && gpu.instanceColored) ? 1 : 0);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uHasVertexColor"), gpu.hasVertexColor ? 1 : 0);

      glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uModel"), 1, GL_FALSE, model.m);
      if (MotionActive())
         glUniformMatrix4fv(INFINITE_UNIFORM_LOC(mProgram, "uMotionDelta"), 1, GL_FALSE, MotionDelta(source, model).m);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uLightMask"), (int)source->LightMask());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uObjectIndex"), source->PassIndex());
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uDrawSlot"), i + 1);
      { float oc[3]; source->ObjectColor(oc); glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uObjectColor"), 1, oc); }
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uDrawRandom"), std::fmod((float)i * 0.618034f, 1.0f));
      glUniformMatrix3fv(INFINITE_UNIFORM_LOC(mProgram, "uNormalMatrix"), 1, GL_FALSE, normalMatrix);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uBaseColor"), 1, material.color);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uFldProgram"), (float)material.fieldProgram);
      glUniform4fv(INFINITE_UNIFORM_LOC(mProgram, "uFldPrm"), 4, material.fieldParams);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uMetallic"), material.metallic);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uRoughness"), material.roughness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uOpacity"), material.opacity);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uShading"), material.shading);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uEmissionColor"), 1, material.emissionColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uEmission"), material.emission);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIor"), material.ior);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSpecular"), material.specular);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uClearcoat"), material.clearcoat);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uClearcoatRoughness"), material.clearcoatRoughness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSubsurface"), material.subsurface);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uSubsurfaceColor"), 1, material.subsurfaceColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSubsurfaceRadius"), material.subsurfaceRadius);
      SetSssUniforms(mProgram, material);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSheen"), material.sheen);
      glUniform3fv(INFINITE_UNIFORM_LOC(mProgram, "uSheenColor"), 1, material.sheenColor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSheenRoughness"), material.sheenRoughness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSheenDir"), material.sheenDirection);
      SetHairUniforms(mProgram, material);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIridescence"), material.iridescence);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIridescenceIor"), material.iridescenceIor);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uIridescenceThickness"), material.iridescenceThickness);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uAnisotropy"), material.anisotropy);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uAnisotropyRotation"), material.anisotropyRotation);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uDispersion"), material.dispersion);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uAlphaCutoff"), material.alphaCutoff);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uTextureAlpha"), material.textureAlpha ? 1 : 0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uTransmission"), material.transmission);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uTransmissionRoughness"), material.transmissionRoughness);

      // A flat mesh (a Plane) has no inside, so culling its back makes it vanish
      // when the camera passes under it: draw both sides, lit from the side seen.
      float extentMin = 1e30f, extentMax = 0.0f;
      for (int k = 0; k < 3; k++)
      {
         extentMin = std::min(extentMin, gpu.hi[k] - gpu.lo[k]);
         extentMax = std::max(extentMax, gpu.hi[k] - gpu.lo[k]);
      }
      const bool twoSided = backfaceCull && ((gpu.hasBounds && extentMax > 0.0f && extentMin <= extentMax * 1e-4f) ||
                                             source->GetMesh().twoSided);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uTwoSided"), twoSided ? 1 : 0);
      {
         const Mesh& ribbonMesh = source->GetMesh();
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uRibbonPrim"),
                     ribbonMesh.twoSided ? (int)(ribbonMesh.ribbonStart / 3) : 0x7fffffff);
         glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uFurMesh"), ribbonMesh.twoSided ? 1 : 0);
      }
      if (twoSided)
         glDisable(GL_CULL_FACE);

      if (gpu.indexCount == 0)
      {
         // Vertices-only mesh (Points to Vertices, with nothing after it that
         // added faces) - draw as points instead of the empty triangle list
         // Empty() used to reject outright. Not handled for the instanced
         // case; instancing a point cloud already has its own path via
         // InstanceOnPointsNode/drawCloudSlot. This shader never writes
         // gl_PointSize, so gl_PointSize is only well-defined (as 1px, via
         // glPointSize's default) while GL_PROGRAM_POINT_SIZE is off - force
         // that explicitly rather than relying on no earlier draw in the
         // frame having left it enabled.
         glDisable(GL_PROGRAM_POINT_SIZE);
         glDrawArrays(GL_POINTS, 0, gpu.vertexCount);
      }
      else if (instanced)
      {
         glDrawElementsInstanced(GL_TRIANGLES, gpu.indexCount, GL_UNSIGNED_INT,
                                 nullptr, (GLsizei)gpu.instanceCount);
         mLastTriangles += (size_t)(gpu.indexCount / 3) * (size_t)gpu.instanceCount;
      }
      else
      {
         glDrawElements(GL_TRIANGLES, gpu.indexCount, GL_UNSIGNED_INT, nullptr);
         mLastTriangles += gpu.indexCount / 3;
      }
      mLastDrawCalls++;
      if (twoSided)
         glEnable(GL_CULL_FACE);

      // Put the secondary maps' wrap mode back to the FBO default they were
      // created with - same reasoning as RestoreSurfaceTexture below: these
      // textures are owned by other nodes and must not be left mutated.
      {
         static const int kMapUnit[] = { 0, 2, 3, 4, 5, 8, 9, 10, 13, 14, 15 };
         for (int map = kMapRoughness; map < kMapCount; map++)
         {
            const unsigned int tex = source->GetMaterialTexture(map);
            if (tex == 0)
               continue;
            glActiveTexture(GL_TEXTURE0 + kMapUnit[map]);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 0.0f);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
         }
         glActiveTexture(GL_TEXTURE0);
      }

      if (surface != 0)
      {
         glActiveTexture(GL_TEXTURE0);
         glBindTexture(GL_TEXTURE_2D, surface);
         RestoreSurfaceTexture();
      }
   };

   // Cloud slots always draw opaque (drawCloudSlot hardcodes uTransmission to
   // 0 - sorted alpha / refraction for overlapping sprites is its own piece
   // of work, left for later), so they're excluded from both the detection
   // and the deferral below.
   // Translucent = a mesh slot with opacity < 1 that is not transmissive
   // (transmissive slots have their own pass). Clouds are excluded for the
   // same reason as above.
   auto isTranslucentMesh = [&](IGeometrySource* s)
   {
      if (s == nullptr || IsCloudSource(s))
         return false;
      const Material m = s->GetMaterial();
      return (m.opacity < 0.999f || m.textureAlpha || m.opacityMapped) && m.transmission <= 0.001f;
   };

   bool anyTransmissive = false;
   if (renderPass == 0)
   {
      for (int i = 0; i < (int)mDraw.size(); i++)
      {
         IGeometrySource* s = mDraw[i];
         if (s != nullptr && !IsCloudSource(s) && s->GetMaterial().transmission > 0.001f)
         {
            anyTransmissive = true;
            break;
         }
      }
   }

   for (int i = 0; i < (int)mDraw.size(); i++)
   {
      IGeometrySource* s = mDraw[i];
      if (s == nullptr)
         continue;
      // Transmissive slots are deferred to the pass below, which needs a
      // snapshot of everything opaque drawn first - sampling the buffer this
      // same draw is writing to would be a feedback loop.
      if (!IsCloudSource(s) && anyTransmissive && s->GetMaterial().transmission > 0.001f)
         continue;
      // Translucent (opacity < 1) meshes wait for the sorted pass below: drawn
      // in slot order with depth write on, a nearer one drawn first hides a
      // farther one that should show through it.
      if (isTranslucentMesh(s))
         continue;
      drawSlot(i);
   }
   benchOpaque.Stop();

   if (anyTransmissive)
   {
      Bench::ConditionalGpuStageTimer benchTransmissive(benchPassRing, "r3d_transmissive", frameId);
      // Snapshot what's been drawn so far into a mipmapped, non-multisampled
      // texture: transmissionRoughness picks a mip the same way sampleEnv()
      // does for reflections, and a multisampled renderbuffer can't be
      // texture-sampled at all.
      const unsigned int currentFbo = multisampling ? mMsFbo : mFbo;
      glBindFramebuffer(GL_READ_FRAMEBUFFER, currentFbo);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mSceneColorFbo);
      glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, currentFbo);

      glBindTexture(GL_TEXTURE_2D, mSceneColorTex);
      glGenerateMipmap(GL_TEXTURE_2D);
      glBindTexture(GL_TEXTURE_2D, 0);

      mProgram = mProgramFull; // transmissive draws use the full program
      glUseProgram(mProgram);
      glActiveTexture(GL_TEXTURE7);
      glBindTexture(GL_TEXTURE_2D, mSceneColorTex);
      glUniform1i(INFINITE_UNIFORM_LOC(mProgram, "uSceneColor"), 7);
      glActiveTexture(GL_TEXTURE0);
      glUniform1f(INFINITE_UNIFORM_LOC(mProgram, "uSceneMaxLod"), mSceneMaxLod);
      glUniform2f(INFINITE_UNIFORM_LOC(mProgram, "uScreenSize"), (float)w, (float)h);

      // No depth write: two overlapping transmissive surfaces both sample the
      // same pre-transmission snapshot rather than compositing against each
      // other correctly - the known thick/overlapping-glass limitation noted
      // on Material::transmission.
      glDepthMask(GL_FALSE);
      for (int i = 0; i < (int)mDraw.size(); i++)
      {
         IGeometrySource* s = mDraw[i];
         if (s == nullptr || s->GetMaterial().transmission <= 0.001f)
            continue;
         drawSlot(i);
      }
      glDepthMask(GL_TRUE);
   }

   // Sorted translucent pass: farthest slot first by the view-space depth of
   // its bounding-box centre, blending over the opaque result, no depth write
   // so a translucent surface never hides another behind it. Per-slot only: an
   // instanced slot or one mesh overlapping itself is not sorted internally.
   {
      struct TranslucentDraw { float depth; int slot; };
      std::vector<TranslucentDraw> translucent;
      for (int i = 0; i < (int)mDraw.size(); i++)
      {
         IGeometrySource* s = mDraw[i];
         if (!isTranslucentMesh(s))
            continue;
         const Mesh& mesh = s->GetMesh();
         if (!mesh.HasGeometry())
            continue;
         const GpuMesh& gpu = mGpu[i];
         float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
         if (gpu.source == (const void*)s && gpu.hasBounds && gpu.meshRevision == s->MeshRevision())
         {
            for (int k = 0; k < 3; k++) { lo[k] = gpu.lo[k]; hi[k] = gpu.hi[k]; }
         }
         else
         {
            // Not uploaded yet (first frame, or edited since): a single-frame
            // render must sort correctly too, so walk the vertices here.
            for (const Vertex& v : mesh.vertices)
            {
               const float pt[3] = { v.px, v.py, v.pz };
               for (int k = 0; k < 3; k++)
               {
                  if (!std::isfinite(pt[k]))
                     continue;
                  lo[k] = std::min(lo[k], pt[k]);
                  hi[k] = std::max(hi[k], pt[k]);
               }
            }
         }
         const float cx = lo[0] <= hi[0] ? 0.5f * (lo[0] + hi[0]) : 0.0f;
         const float cy = lo[1] <= hi[1] ? 0.5f * (lo[1] + hi[1]) : 0.0f;
         const float cz = lo[2] <= hi[2] ? 0.5f * (lo[2] + hi[2]) : 0.0f;
         const Mat4 model = s->GetModelMatrix();
         const float wx = model.m[0]*cx + model.m[4]*cy + model.m[8]*cz + model.m[12];
         const float wy = model.m[1]*cx + model.m[5]*cy + model.m[9]*cz + model.m[13];
         const float wz = model.m[2]*cx + model.m[6]*cy + model.m[10]*cz + model.m[14];
         const float viewZ = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
         translucent.push_back({ viewZ, i });
      }
      // View space looks down -Z, so the farthest surface has the smallest z.
      std::stable_sort(translucent.begin(), translucent.end(),
                       [](const TranslucentDraw& a, const TranslucentDraw& b) { return a.depth < b.depth; });
      if (!translucent.empty())
      {
         mProgram = mProgramFull; // blended draws use the full program
         glUseProgram(mProgram);
         glDepthMask(GL_FALSE);
         for (const TranslucentDraw& t : translucent)
            drawSlot(t.slot);
         glDepthMask(GL_TRUE);
      }
   }

   glBindVertexArray(0);
   for (int k = 0; k < 4; k++)
      glDisable(GL_CLIP_DISTANCE0 + k);
   glUseProgram(0);

   // Resolve the multisampled buffer down into the texture the graph reads.
   // Scissor is already off, which matters here: a blit is clipped by it too.
   if (multisampling)
   {
      Bench::ConditionalGpuStageTimer benchResolve(benchPassRing, "r3d_resolve", frameId);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, mMsFbo);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mFbo);
      // Depth comes along only when the post stage or a Volume node will read it.
      glBlitFramebuffer(0, 0, w, h, 0, 0, w, h,
                        GL_COLOR_BUFFER_BIT | ((PostActive() || HdrActive() || MotionActive() || mDepthWanted) ? GL_DEPTH_BUFFER_BIT : 0), GL_NEAREST);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
   }

   mDepthResolved = !multisampling || PostActive() || HdrActive() || MotionActive() || mDepthWanted;
   if (PostActive() && !mVelocityPass)
   {
      Bench::ConditionalGpuStageTimer benchPost(benchPassRing, "r3d_post", frameId);
      RunPost(proj, proj.m[11] == 0.0f, w, h);
   }
   if (renderPass == kVectorPass && !mVelocityPass && mFaceOverride < 0)
   {
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mFbo);
      if (mHasPrev && mVelocity.fbo != 0)
      {
         glBindFramebuffer(GL_READ_FRAMEBUFFER, mVelocity.fbo);
         glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
         glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
      }
      else
      {
         glClearColor(0.5f, 0.5f, 0.0f, 1.0f); // no frame before this one: nothing moved
         glClear(GL_COLOR_BUFFER_BIT);
      }
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
   }
   else if (MotionActive() && mHasPrev && !mVelocityPass && mVelocity.fbo != 0)
      RunMotionBlur(proj, viewProj, w, h);
   if (HdrActive() && mFaceOverride < 0 && !mVelocityPass) // a panorama runs the finish once, on the unwrapped picture
   {
      Bench::ConditionalGpuStageTimer benchHdr(benchPassRing, "r3d_hdr", frameId);
      RunHdr(mColorTex, mDepthTex, w, h, mFbo);
   }

   // --- restore, or every 2D node after this draws wrongly ------------
   if (!prevDepth) glDisable(GL_DEPTH_TEST);
   glBindSampler(15, 0);
   if (!prevCull) glDisable(GL_CULL_FACE);
   if (rig != nullptr && rig->wireframe)
      glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
   if (!prevBlend) glDisable(GL_BLEND);
   if (prevScissor)
   {
      glEnable(GL_SCISSOR_TEST);
      glScissor(prevScissorBox[0], prevScissorBox[1], prevScissorBox[2], prevScissorBox[3]);
   }
   glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
   glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);

   mRevision = NextTextureRevision();
}
