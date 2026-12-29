// Metal backend of the engine RHI. See Rhi.h.
#include "engine/ContentHash.h"
#include "engine/rhi/Rhi.h"
#include "engine/rhi/RasterRecords.h"
#include "engine/rhi/CleanLight.h"
#include "nodes/Render3DHair.h"
#include "nodes/Render3DSheen.h"
#include "nodes/Render3DThinFilm.h"
#include "nodes/Render3DMicro.h"
#include "nodes/Render3DTonemap.h"
#include "nodes/Render3DMaterial.h"
#include "nodes/Render3DDenoise.h"
#include "nodes/Render3DBsdf.h"
#include "nodes/Render3DFresnel.h"
#include "nodes/Render3DShared.h"
#include "nodes/Render3DAb.h"
#include "field/MaterialRegistry.h"
#include "engine/LightClusters.h"

#include <deque>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sys/sysctl.h>
#include <map>
#include <chrono>
#include <thread>
#include <utility>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <MetalFX/MetalFX.h>
#include <OpenGL/CGLIOSurface.h>
#include <OpenGL/CGLCurrent.h>
#include <OpenGL/gl3.h>
#include <OpenGL/gl3ext.h>

namespace rhi
{
   namespace
   {
      std::string gLastError;
      // Blocks until the GPU is done with `cb`; a failed buffer is counted and logged, never silent.
      void WaitChecked(id<MTLCommandBuffer> cb, const char* where)
      {
         [cb waitUntilCompleted];
         if (cb.status != MTLCommandBufferStatusError)
            return;
         NSError* e = cb.error;
         gGpuLastError = std::string(where) + ": " + (e != nil ? e.localizedDescription.UTF8String : "command buffer failed");
         gGpuErrors++;
         std::fprintf(stderr, "Infinite: GPU error in %s\n", gGpuLastError.c_str());
      }
      // 2.4 (macOS 12) brings the ray query that tests cut-outs mid-walk; before it a ray starts again at each hole.
      MTLLanguageVersion MslVersion()
      {
         if (@available(macOS 12.0, *)) return MTLLanguageVersion2_4;
         return MTLLanguageVersion2_3;
      }
      // Compile macros plus the active A/B switches (Render3DAb.h).
      NSDictionary* AbMacros(NSDictionary* base)
      {
         NSMutableDictionary* d = [NSMutableDictionary dictionaryWithDictionary:base ?: @{}];
         for (const std::string& m : R3dAbMacros())
            d[[NSString stringWithUTF8String:m.c_str()]] = @1;
         return d;
      }
      // Logs a failed shader or pipeline and keeps the first one for the node: what failed plus the compiler's
      // first error line (the full text goes to the log).
      // The compiler's first error line, at most 160 chars.
      std::string FirstError(NSError* err)
      {
         std::string msg = err ? std::string([[err localizedDescription] UTF8String] ?: "") : std::string("not built");
         const size_t e = msg.find("error:");
         if (e != std::string::npos)
         {
            const size_t ls = msg.rfind('\n', e);
            msg = msg.substr(ls == std::string::npos ? 0 : ls + 1);
         }
         msg = msg.substr(0, msg.find('\n'));
         if (msg.size() > 160)
            msg = msg.substr(0, 157) + "...";
         return msg;
      }
      void EngineFail(NSString* what, NSError* err)
      {
         NSLog(@"%@: %@", what, err);
         if (!gLastError.empty())
            return;
         gLastError = std::string([what UTF8String]) + ": " + FirstError(err);
      }
   }
   const std::string& LastError() { return gLastError; }
   // The Vulkan backend's failures (VulkanDevice.cpp) go to the same first-error line.
   void VulkanFail(const std::string& what)
   {
      NSLog(@"%s", what.c_str());
      if (gLastError.empty())
         gLastError = what;
   }
#if defined(INFINITE_VULKAN) && defined(__arm64__)
   std::unique_ptr<Device> CreateVulkanDevice();
#endif
namespace
{
   NSString* const kTestShader = @R"(
#include <metal_stdlib>
using namespace metal;
struct VOut { float4 pos [[position]]; };
vertex VOut tri_vs(uint vid [[vertex_id]])
{
   const float2 p[3] = { float2(-0.6, -0.6), float2(0.6, -0.6), float2(0.0, 0.6) };
   VOut o; o.pos = float4(p[vid], 0.0, 1.0); return o;
}
fragment float4 tri_fs(VOut in [[stage_in]], constant float3& c [[buffer(0)]]) { return float4(c, 1.0); }
)";


   NSString* const kRasterShader = @R"(
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace metal::raytracing;
// Hair: Render3DHair.h's Chiang fibre BSDF (shared with GL).
typedef float2 vec2;
typedef float3 vec3;
typedef float4 vec4;
typedef int3 ivec3;
typedef float3x3 mat3;
#define HAIR_ATAN2(y, x) atan2(y, x)
#define HAIR_OUT thread float&
)" R3D_HAIR_SRC R"(
struct LightU { float4 vec; float4 aim; float4 color; float4 terms; float4 spot; }; // terms: diffuse, specular, falloff, cutoff; spot: angle, penumbra, area w, h
struct FrameU
{
   float4x4 viewProj;
   float4 eye;      // xyz, w = rim
   float4 ambient;  // xyz linear
   float4 sky, horizon, ground; // xyz linear
   float4 params;   // exposure, tonemap, envIntensity, lightCount
   float4x4 lightVP;
   float4 shP;      // enabled, light index, bias (depth units), strength
   float4 shQ;      // texel, softness
   float4 gi;       // enabled, strength, frame index, rays
   float4 envm;     // x: 1 = HDRI map, +2 = HDRI background; y rotation (rad); z max lod (GL levels); w the map's base lod
   LightU lights[8]; // vec.w = type, aim.w unused
   float4 fld;      // x: the Field material programs' t
};
)" R3D_MAT_MSL R"(
//@FLD_MAT_LIB@
#ifndef FLD_MAT_ANY
#define FLD_MAT_ANY 0
#endif
struct InstU { float4x4 model; float4x4 normalM; MatRec mat; }; // the material: Render3DMaterial.h (all zeros = plain)
// Row 4.2 light linking: light i does not light an object whose record has bit i of `unlit` set (lights 0..31).
inline bool unlitBy(float unlit, int i) { return i < 32 && ((as_type<uint>(unlit) >> uint(i)) & 1u) != 0u; }
// INV_POS: the second, invariant compile used by the depth prepass and the shaded runs after it (exact same depth);
// plain raster keeps the faster non-invariant build.
#ifdef INV_POS
#define VPOS [[position, invariant]]
#else
#define VPOS [[position]]
#endif
struct VOut { float4 pos VPOS; float3 wp; float3 n; float2 uv; float3 lp; float3 cw; float3 tint; float orand [[flat]]; uint iid [[flat]]; }; // cw: curvature, cavity (row 4.4), attr (row 3.3); orand: the copy's random (row 7.2)

vertex VOut r_vs(uint vid [[vertex_id]], const device float* v [[buffer(0)]], constant FrameU& f [[buffer(1)]],
                 constant InstU& m [[buffer(2)]])
{
   const float3 p = float3(v[vid * 6 + 0], v[vid * 6 + 1], v[vid * 6 + 2]);
   const float3 n = float3(v[vid * 6 + 3], v[vid * 6 + 4], v[vid * 6 + 5]);
   const float4 w = m.model * float4(p, 1.0);
   float4 c = f.viewProj * w;
   c.z = (c.z + c.w) * 0.5; // GL clip depth -1..1 to Metal 0..1
   c.y = -c.y;              // the shared image is read by GL, whose row 0 is the bottom
   VOut o; o.pos = c; o.wp = w.xyz; o.n = (m.normalM * float4(n, 0.0)).xyz; o.uv = float2(0.0); o.lp = p; o.cw = float3(0.0); o.tint = float3(1.0); o.orand = m.mat.objRand; o.iid = 0u; return o;
}

float3 sampleEnv(constant FrameU& f, texture2d<float> et, float3 dir, float rough)
{
   if ((int(f.envm.x) & 1) != 0)
   {
      // Render 3D's equirect lookup: u from atan(z, x) + rotation, v = 0 at the zenith; lod = rough * max lod.
      constexpr sampler es(s_address::repeat, t_address::clamp_to_edge, filter::linear, mip_filter::linear);
      const float2 uv = float2((atan2(dir.z, dir.x) + f.envm.y) / 6.28318530718 + 0.5, acos(clamp(dir.y, -1.0, 1.0)) / 3.14159265359);
      return et.sample(es, uv, level(max(clamp(rough, 0.0, 1.0) * f.envm.z - f.envm.w, 0.0))).rgb * f.params.z;
   }
   const float t = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);
   const float3 lower = mix(f.ground.xyz, f.horizon.xyz, smoothstep(0.0, 0.5, t));
   const float3 env = mix(lower, f.sky.xyz, smoothstep(0.5, 1.0, t));
   return mix(env, f.horizon.xyz, rough * rough) * f.params.z;
}
)" R3D_SHARED_SRC R3D_AREA_SRC R3D_BSDF_SRC R3D_FRESNEL_SRC R3D_THINFILM_SRC R3D_MICRO_SRC R3D_BEVEL_SRC R"(
// Thin film over the specular lobes (Render3DThinFilm.h, shared with GL): a gain on the lobe, at the view angle.
float3 iridGain(float w, float ior, float thick, float nV, float3 f0)
{
   return w > 0.0 ? thinFilmGain(nV, ior, thick, f0, w) : float3(1.0);
}
// Height-correlated Smith G2 (row 5.7): Schlick's separable form lost the grazing sun on far flat ground.
#define R3D_G2(nv, nl, r) ggxG2(nv, nl, r)
float3 fresnel(float cosT, float3 f0) { return fresnelExact(cosT, f0); }
float shadowFactor(constant FrameU& f, depth2d<float> sm, float3 wp, float3 n, float3 ld)
{
   const float4 lp = f.lightVP * float4(wp, 1.0);
   const float3 pr = lp.xyz / max(lp.w, 1e-6);
   const float2 uv = float2(pr.x * 0.5 + 0.5, 0.5 - pr.y * 0.5);
   const float z = pr.z * 0.5 + 0.5;
   if (z > 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 1.0;
   const float cosL = clamp(dot(n, ld), 0.05, 1.0);
   const float bias = f.shP.z * (1.0 + min(sqrt(1.0 - cosL * cosL) / cosL, 10.0));
   constexpr sampler cs(coord::normalized, filter::linear, address::clamp_to_edge, compare_func::less_equal);
   float lit = 0.0;
   for (int x = -1; x <= 1; x++)
      for (int y = -1; y <= 1; y++)
         lit += sm.sample_compare(cs, uv + float2(float(x), float(y)) * f.shQ.x * f.shQ.y, z - bias);
   return mix(1.0, lit / 9.0, f.shP.w);
}
struct SkyOut { float4 pos [[position]]; };
struct RTArgs { instance_acceleration_structure tlas; };
bool occluded(instance_acceleration_structure tlas, float3 o, float3 d, float tmax)
{
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   it.accept_any_intersection(true);
   ray r(o, d, 0.0, tmax);
   intersection_result<triangle_data, instancing> h = it.intersect(r, tlas, 1); // bit 0: shadow casters
   return h.type == intersection_type::triangle;
}
// Row 5.6: distance to the nearest shadow caster along o + d t, tmax when none.
float hitDist(instance_acceleration_structure tlas, float3 o, float3 d, float tmax)
{
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   ray r(o, d, 0.0, tmax);
   intersection_result<triangle_data, instancing> h = it.intersect(r, tlas, 1);
   return h.type == intersection_type::triangle ? h.distance : tmax;
}
// A sun's shadow as its disc (angleDeg across, as settle's cone and Cycles' sun angle): four probe rays first; only
// where they disagree (the penumbra) twelve more on a golden-angle spiral, turned and jittered per
// pixel by a hash so the thin sampling reads as fine grain, not bands. 0 = fully blocked, 1 = open.
uint pcg(uint v);
float rnd(thread uint& s);
struct RInst;
float shadowT(instance_acceleration_structure tlas, constant RInst* inst, bool thru, float3 o, float3 d, float tmax, int li = -1);
// thru (row 5.2): the receiver is a strand, so other strands pass light (see shadowT); inst may be null when false.
float sunVis(instance_acceleration_structure tlas, constant RInst* inst, bool thru, float3 o, float3 ld, float angleDeg, float2 pix, int li = -1)
{
   if (angleDeg <= 0.0) return shadowT(tlas, inst, thru, o, ld, 1e4, li);
   const float tr = tan(angleDeg * 0.5 * 0.017453292);
   const float3 ax = abs(ld.y) < 0.99 ? normalize(cross(ld, float3(0.0, 1.0, 0.0))) : float3(1.0, 0.0, 0.0);
   const float3 ay = cross(ld, ax);
   uint s = pcg(uint(pix.x) * 7919u + 104729u * uint(pix.y) + 31u);
   const float rot = 6.2831853 * rnd(s);
   // Four probes in a cross at 0.9 of the disc: one pair always spans the edge whichever way it runs, so the
   // penumbra never snaps to 0/1 (two opposite probes agree whenever they lie along the edge -> dither).
   float v = 0.0;
   for (int i = 0; i < 4; i++)
   {
      const float an = rot + float(i) * 1.5707963;
      v += shadowT(tlas, inst, thru, o, normalize(ld + (ax * cos(an) + ay * sin(an)) * (0.9 * tr)), 1e4, li);
   }
   if (v == 0.0 || v == 4.0) return v * 0.25;
   for (int i = 0; i < 12; i++)
   {
      const float an = rot + 0.7853982 + float(i) * 2.399963, r = sqrt((float(i) + rnd(s)) / 12.0) * tr;
      v += shadowT(tlas, inst, thru, o, normalize(ld + (ax * cos(an) + ay * sin(an)) * r), 1e4, li);
   }
   return v / 16.0;
}
struct RInst { ulong vb; ulong ib; ulong uvb; ulong wr; ulong cb; ulong pad; float4x4 normalM; MatRec mat; }; // the rays' view: mesh buffers + the same record (base times the albedo map's mean on GI rays)
// The colour the mesh itself carries at a hit (white without one).
inline float3 meshTint(constant RInst& I, uint3 ix, float3 w)
{
   if (I.mat.tint < 0.5 || I.cb == 0) return float3(1.0);
   const device packed_float3* c = reinterpret_cast<const device packed_float3*>(I.cb);
   return float3(c[ix.x]) * w.x + float3(c[ix.y]) * w.y + float3(c[ix.z]) * w.z;
}
// Row 4.2 shadow linking: li >= 0 only for a light some object lets through (color.w -1); that object's bit li is set.
// The record of what a ray hit. Copies merged into one structure are its geometries: the first has the structure's own
// record, the others follow each other from the one its normalM[3][3] names.
template <typename H> inline uint recOf(constant RInst* inst, H h) { return h.geometry_id == 0u ? uint(h.instance_id) : as_type<uint>(inst[h.instance_id].normalM[3][3]) + h.geometry_id; }
inline bool noShadowBy(constant RInst* inst, uint id, int li) { return li >= 0 && li < 32 && ((as_type<uint>(inst[id].mat.noShadow) >> uint(li)) & 1u) != 0u; }
inline int shLink(constant LightU& L, int i) { return L.color.w < -0.5 ? i : -1; }
// Row 5.2: a shadow ray's visibility. Light reaching a strand passes the other strands by exp(-0.7) each, re-traced
// from every strand hit up to 4 (FINISH_PLAN 6.12; the forward scatter of Zinke's dual scattering, which Cycles gets
// from many bounces through bright fibres); a strand still blocks fully what lies under it (skin, floor), as in Cycles.
float shadowT(instance_acceleration_structure tlas, constant RInst* inst, bool thru, float3 o, float3 d, float tmax, int li)
{
   if (!occluded(tlas, o, d, tmax)) return 1.0;
   if (!thru && li < 0) return 0.0;
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   float T = 1.0, t0 = 0.0;
   for (int k = 0, s = 0; k < 4 && s < 8; s++)
   {
      ray r(o, d, t0, tmax);
      intersection_result<triangle_data, instancing> h = it.intersect(r, tlas, 1);
      if (h.type != intersection_type::triangle) return T;
      if (noShadowBy(inst, recOf(inst, h), li)) { t0 = h.distance + 1e-4; continue; } // this object lets the light through
      if (!thru) return 0.0;
      k++;
      constant RInst& I = inst[recOf(inst, h)];
      if (I.mat.strandFrom < 0.5 || float(h.primitive_id) < I.mat.strandFrom - 1.0) return 0.0;
      T *= 0.49658530; // exp(-0.7)
      t0 = h.distance + 1e-4;
   }
   return T;
}
// A strand's sun: one ray per pixel in the disc (hashed per pixel and frame), through shadowT; the 16-ray penumbra
// search times a 4-hit re-trace over every hair pixel is what the live frame cannot afford (FINISH_PLAN 6.12).
float sunVisStrand(instance_acceleration_structure tlas, constant RInst* inst, float3 o, float3 ld, float angleDeg, float2 pix, float frame, int li = -1)
{
   if (angleDeg <= 0.0) return shadowT(tlas, inst, true, o, ld, 1e4, li);
   const float tr = tan(angleDeg * 0.5 * 0.017453292);
   const float3 ax = abs(ld.y) < 0.99 ? normalize(cross(ld, float3(0.0, 1.0, 0.0))) : float3(1.0, 0.0, 0.0);
   const float3 ay = cross(ld, ax);
   uint sd = pcg(uint(pix.x) * 7919u + 104729u * uint(pix.y) + 31u * uint(frame));
   const float an = 6.2831853 * rnd(sd), r = sqrt(rnd(sd)) * tr;
   return shadowT(tlas, inst, true, o, normalize(ld + (ax * cos(an) + ay * sin(an)) * r), 1e4, li);
}
float3 cosineDir(float3 n, float u1, float u2);
// One hit: closest hit -> vertex normal, Lambert from every light (RT shadowed), ambient, env spec. Miss -> env.
// hp/hn/alb return the hit (alb = diffuse albedo, 0 on a miss) so GI can take one more bounce from it.
float3 shadeHit(constant FrameU& f, texture2d<float> et, instance_acceleration_structure tlas, constant RInst* inst, array<texture2d<float>, 64> maps, float3 o, float3 d, float rough,
                bool giMode, thread float3& hp, thread float3& hn, thread float3& alb, thread float3& mir, bool withEnv = true, int pick = -1,
                bool withSpec = true, float2 envU = float2(-1.0), float3 missDir = float3(0.0))
{
   alb = float3(0.0); mir = float3(0.0);
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   ray r(o, d, 0.0, 1e4);
   intersection_result<triangle_data, instancing> h = it.intersect(r, tlas);
   if (h.type != intersection_type::triangle) return giMode ? sampleEnv(f, et, d, 1.0) * f.ambient.xyz * 3.0 : sampleEnv(f, et, any(missDir != 0.0) ? missDir : d, rough);
   constant RInst& I = inst[recOf(inst, h)];
   const device uint* ib = reinterpret_cast<const device uint*>(I.ib);
   const device float* vb = reinterpret_cast<const device float*>(I.vb);
   const uint3 ix = uint3(ib[h.primitive_id * 3], ib[h.primitive_id * 3 + 1], ib[h.primitive_id * 3 + 2]);
   const float2 bc = h.triangle_barycentric_coord;
   const float3 w = float3(1.0 - bc.x - bc.y, bc.x, bc.y);
   float3 nl = float3(vb[ix.x * 6 + 3], vb[ix.x * 6 + 4], vb[ix.x * 6 + 5]) * w.x
             + float3(vb[ix.y * 6 + 3], vb[ix.y * 6 + 4], vb[ix.y * 6 + 5]) * w.y
             + float3(vb[ix.z * 6 + 3], vb[ix.z * 6 + 4], vb[ix.z * 6 + 5]) * w.z;
   float3 n = normalize((I.normalM * float4(nl, 0.0)).xyz);
   if (dot(n, d) > 0.0) n = -n;
   const float3 p = o + d * h.distance;
   const bool hairH = I.mat.hairRadialNeg < 0.0 && float(h.primitive_id) >= I.mat.hairFrom;
   float3 base = hairH ? hairAlbedo(float3(I.mat.hairSigma), -I.mat.hairRadialNeg) : float3(I.mat.base) * meshTint(I, ix, w); float metal = hairH ? 0.0 : I.mat.metallic;
   float hitRough = I.mat.roughness; float3 hitEm = float3(I.mat.emission);
#if FLD_MAT_ANY
   // Field material program (row 1.4): reflection and GI rays see what the camera sees. Base, metallic, roughness and
   // emission at the hit's local position and mesh uv; its normal, height and cut stay with the camera hit.
   if (abs(I.mat.program) > 0.5 && !hairH)
   {
      float2 uv = float2(0.0);
      if (I.uvb != 0)
      {
         const device float* uvp = reinterpret_cast<const device float*>(I.uvb);
         uv = float2(uvp[ix.x * 2], uvp[ix.x * 2 + 1]) * w.x + float2(uvp[ix.y * 2], uvp[ix.y * 2 + 1]) * w.y + float2(uvp[ix.z * 2], uvp[ix.z * 2 + 1]) * w.z;
      }
      const float3 lp = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]) * w.x + float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]) * w.y
                      + float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]) * w.z;
      FldMat fo;
      fo.base = base; fo.roughness = hitRough; fo.metallic = metal; fo.normal = float3(0.0, 0.0, 1.0); fo.height = 0.0;
      fo.emission = hitEm; fo.opacity = 1.0; fo.mask = 1.0;
      fo.prm0 = float4(I.mat.p0, I.mat.p1, I.mat.p2, I.mat.p3); fo.prm1 = float4(I.mat.p4, I.mat.p5, I.mat.p6, I.mat.p7); fo.prm2 = float4(I.mat.p8, I.mat.p9, I.mat.p10, I.mat.p11); fo.prm3 = float4(I.mat.p12, I.mat.p13, I.mat.p14, I.mat.p15);
      float3 fw = float3(0.0);
      if (I.wr != 0)
      {
         const device float* wp2 = reinterpret_cast<const device float*>(I.wr);
         fw = float3(wp2[ix.x * 3], wp2[ix.x * 3 + 1], wp2[ix.x * 3 + 2]) * w.x + float3(wp2[ix.y * 3], wp2[ix.y * 3 + 1], wp2[ix.y * 3 + 2]) * w.y + float3(wp2[ix.z * 3], wp2[ix.z * 3 + 1], wp2[ix.z * 3 + 2]) * w.z;
      }
      fldMatDispatch(int(abs(I.mat.program) + 0.5), fo, lp, n, uv, f.fld.x, p, -d, float4(0.0, I.mat.objRand, fw.x, fw.y), float4(fw.z, 0.0, 0.0, 0.0), maps, float4(I.mat.fimg0, I.mat.fimg1, I.mat.fimg2, I.mat.fimg3), 2.0);
      base = max(fo.base, float3(0.0)); metal = clamp(fo.metallic, 0.0, 1.0); hitRough = clamp(fo.roughness, 0.045, 1.0); hitEm = fo.emission;
   }
#endif
   float3 envIrr = sampleEnv(f, et, n, 1.0) * f.ambient.xyz * 3.0; // same ambient convention as r_fs
   if (envU.x >= 0.0 && withEnv)
   {
      // A bounce's sky light, occluded: one cosine ray, the env along it when it escapes. The unoccluded form above lit
      // every off-screen wall of a room with the whole sky (interior case 7x Cycles' brightness).
      const float3 sd = cosineDir(n, envU.x, envU.y);
      envIrr = occluded(tlas, p + n * f.shQ.w, sd, 1e4) ? float3(0.0) : sampleEnv(f, et, sd, 1.0) * f.ambient.xyz * 3.0;
   }
   float3 diff = float3(0.0);
   const int count = int(f.params.w);
   // pick >= 0: one light chosen by the caller, weighted by the light count (unbiased, one shadow ray per bounce).
   const int i0 = pick >= 0 ? min(pick, max(count - 1, 0)) : 0;
   const int i1 = pick >= 0 ? i0 + 1 : count;
   const float lw = pick >= 0 ? float(count) : 1.0;
   for (int i = i0; i < 8; i++)
   {
      if (i >= i1 || i >= count) break;
      constant LightU& L = f.lights[i];
      const int type = int(L.vec.w);
      if (unlitBy(I.mat.unlit, i)) continue;
      if (type == 3) { diff += L.color.xyz * L.terms.x * 3.14159265 * lw; continue; }
      float3 ld; float atten = 1.0;
      if (type == 1 || type == 4 || type == 5)
      {
         const float3 tl = L.vec.xyz - p; const float dist = length(tl);
         ld = tl / max(dist, 1e-4);
         atten = lightFalloff(dist, L.terms.z);
         if (L.terms.w > 0.0 && dist > L.terms.w) atten = 0.0;
         if (type == 4)
         {
            const float cosCur = spotCos(-ld, L.aim.xyz, L.spot.x);
            const float cosOuter = cos(abs(L.spot.x) * 0.017453292);
            atten *= cosCur > cosOuter ? 1.0 : 0.0;
         }
         if (type == 5) { const float cl = dot(-ld, L.aim.xyz); atten *= max(cl, 0.0) * areaSpreadK(L.spot.y, cl); }
      }
      else ld = normalize(L.vec.xyz);
      if (atten > 0.0)
      {
         const float tm = (type == 1 || type == 4 || type == 5) ? max(length(L.vec.xyz - p) - 0.01, 0.0) : 1e4;
         if (L.color.w < 0.5 && shadowT(tlas, inst, false, p + n * f.shQ.w, ld, tm, shLink(L, i)) < 0.5) atten *= (1.0 - f.shP.w);
      }
      diff += L.color.xyz * atten * max(dot(n, ld), 0.0) * L.terms.x * lw;
   }
   const float3 spec = sampleEnv(f, et, reflect(d, n), hitRough) * metal * base;
   hp = p; hn = n; alb = base * (1.0 - metal); mir = base * metal;
   // Lambert radiance: base/pi * light irradiance (r_fs's direct term), env as r_fs's ambient.
   // withEnv false: the caller's next bounce carries the env; withSpec false: the caller follows the mirror direction.
   return alb * ((withEnv ? envIrr : float3(0.0)) + diff / 3.14159265) + (withSpec ? spec : float3(0.0)) + hitEm;
}
float3 cosineDir(float3 n, float u1, float u2);
float rnd(thread uint& s);
float3 ggxSampleH(float3 n, float a, float u1, float u2);
// Screen-space radiance feedback: a hit that is on screen (same distance and facing as the guide there) reads
// last frame's accumulated GI irradiance at that pixel. alb * it is the hit's indirect light with every bounce,
// converging frame by frame; off-screen hits fall back to an explicit bounce.
struct PrevU { float4x4 vp; float4 eye; }; // the camera the history and its guide were drawn with
bool histAt(constant PrevU& pv, texture2d<float> nz, texture2d<float> hist, float3 p, float3 n, thread float3& irr)
{
   const float4 c = pv.vp * float4(p, 1.0);
   if (c.w <= 1e-4) return false;
   const float2 ndc = c.xy / c.w;
   if (abs(ndc.x) >= 1.0 || abs(ndc.y) >= 1.0) return false;
   const float2 sz = float2(nz.get_width(), nz.get_height());
   const uint2 q = uint2(min((ndc * 0.5 + 0.5) * sz, sz - 1.0)); // row 0 is GL's bottom, as in tr_fs
   const float4 g = nz.read(q);
   const float dist = length(p - pv.eye.xyz);
   if (g.w <= 0.0 || abs(g.w - dist) > 0.02 * dist + 0.01 || dot(g.xyz, n) < 0.8) return false;
   irr = hist.read(q).rgb;
   return true;
}
// The world's light memory (3d-goals B3): what the picture cannot answer, because the place is off screen or hidden. A
// hash grid of cells in world space (a size that grows with the distance from the eye, six facings) keeps the bounce
// light arriving at each. Every bounce ray adds what it learnt, a hit reads it back, so light keeps bouncing from
// frame to frame; wl_k folds each frame's samples into the means and lets go of cells nobody has asked for in a while.
// Slot: key, samples this frame, their r g b (fixed point), the mean's r g b, how many samples it stands on, last frame.
constant uint kWlSlots = 1u << 19;
constant uint kWlWords = 10u;
constant float kWlScale = 256.0;
constant float kWlCell = 0.03;
uint wlMix(uint h) { h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; return h ^ (h >> 16); }
float wlSize(float3 p, float3 eye, thread int& lv) { lv = int(ceil(log2(max(distance(p, eye) * kWlCell, 1e-5)))); return exp2(float(lv)); }
int wlFind(device atomic_uint* wl, float3 p, float3 n, float cell, int lv, bool add)
{
   const int3 q = int3(floor(p / cell));
   const float3 a = abs(n);
   const uint face = a.x > a.y && a.x > a.z ? (n.x > 0.0 ? 0u : 1u) : a.y > a.z ? (n.y > 0.0 ? 2u : 3u) : (n.z > 0.0 ? 4u : 5u);
   const uint h = wlMix(uint(q.x) + wlMix(uint(q.y) + wlMix(uint(q.z) + wlMix(face + 8u * uint(lv + 64)))));
   const uint key = max(wlMix(h ^ 0x9e3779b9u), 1u);
   for (uint k = 0; k < 8u; k++)
   {
      const uint s = ((h + k) & (kWlSlots - 1u)) * kWlWords;
      uint have = atomic_load_explicit(&wl[s], memory_order_relaxed);
      if (have == key) return int(s);
      if (have != 0u) continue;
      if (!add) return -1;
      if (atomic_compare_exchange_weak_explicit(&wl[s], &have, key, memory_order_relaxed, memory_order_relaxed) || have == key) return int(s);
   }
   return -1;
}
// The bounce light at a place, false while too little is known. j jitters the place within the surface (cells blur into
// each other); from: where the ray came from, as a cell reaches round a corner tighter than itself.
bool wlRead(device atomic_uint* wl, float3 eye, float3 p, float3 n, float3 from, float3 j, thread float3& irr)
{
   int lv; const float cell = wlSize(p, eye, lv);
   if (distance(p, from) < cell) return false;
   const int s = wlFind(wl, p + (j - n * dot(j, n)) * cell, n, cell, lv, false);
   if (s < 0 || atomic_load_explicit(&wl[s + 8], memory_order_relaxed) < 32u) return false; // fewer, and one lucky sample shows as a bright spot
   irr = float3(as_type<float>(atomic_load_explicit(&wl[s + 5], memory_order_relaxed)), as_type<float>(atomic_load_explicit(&wl[s + 6], memory_order_relaxed)),
                as_type<float>(atomic_load_explicit(&wl[s + 7], memory_order_relaxed)));
   return true;
}
void wlAdd(device atomic_uint* wl, float3 eye, float3 p, float3 n, float3 v)
{
   if (!all(isfinite(v))) return;
   int lv; const float cell = wlSize(p, eye, lv);
   const int s = wlFind(wl, p, n, cell, lv, true);
   if (s < 0 || atomic_load_explicit(&wl[s + 1], memory_order_relaxed) > 4096u) return; // the sums stay in 32 bits
   const uint3 q = uint3(clamp(v, 0.0, 64.0) * kWlScale + 0.5);
   atomic_fetch_add_explicit(&wl[s + 1], 1u, memory_order_relaxed);
   atomic_fetch_add_explicit(&wl[s + 2], q.x, memory_order_relaxed);
   atomic_fetch_add_explicit(&wl[s + 3], q.y, memory_order_relaxed);
   atomic_fetch_add_explicit(&wl[s + 4], q.z, memory_order_relaxed);
}
// u: this frame, the most samples a mean may stand on (few while the light changes, so it follows), frames kept unasked,
// 1 on the frame a light changed: what was known is wrong everywhere at once, so it is dropped.
kernel void wl_k(device uint* wl [[buffer(0)]], constant uint4& u [[buffer(1)]], uint i [[thread_position_in_grid]])
{
   device uint* c = wl + i * kWlWords;
   if (c[0] == 0u) return;
   if (u.w > 0u) c[8] = 0u;
   if (c[1] > 0u)
   {
      const float k = float(c[1]), n = float(min(c[8], u.y));
      const float3 sum = float3(float(c[2]), float(c[3]), float(c[4])) / kWlScale;
      const float3 m = (float3(as_type<float>(c[5]), as_type<float>(c[6]), as_type<float>(c[7])) * n + sum) / (n + k);
      c[5] = as_type<uint>(m.x); c[6] = as_type<uint>(m.y); c[7] = as_type<uint>(m.z);
      c[8] = min(uint(n + k), u.y); c[9] = u.x;
      c[1] = c[2] = c[3] = c[4] = 0u;
   }
   else if (u.x - c[9] > u.z) for (uint k = 0; k < kWlWords; k++) c[k] = 0u;
}
// Reflection: the hit plus its indirect light (walls lit only by bounce light must not mirror black).
// Noisy per frame; res_fs accumulates reflections over time.
// A ray that leaves the scene reads the sky prefiltered over the lobe along the mirror direction (its expected value),
// not along its own jittered direction: one sample of a sun disc in the sky made a speckled blob on the glitter path.
float3 traceReflection(constant PrevU& pv, constant FrameU& f, texture2d<float> et, instance_acceleration_structure tlas, constant RInst* inst, array<texture2d<float>, 64> maps, float3 o, float3 d, float rough, thread uint& seed,
                       texture2d<float> nz, texture2d<float> hist, bool hv, float3 dMirror, device atomic_uint* wl, bool wlOn)
{
   float3 hp, hn, alb, mir;
   const bool bounce = f.gi.x > 0.5;
   float3 L = shadeHit(f, et, tlas, inst, maps, o, d, rough, false, hp, hn, alb, mir, !bounce, -1, true, float2(-1.0), dMirror);
   float3 irr;
   if (any(alb > 0.0) && bounce && hv && histAt(pv, nz, hist, hp, hn, irr))
      L += alb * irr * f.gi.y;
   else if (any(alb > 0.0) && bounce && wlOn && wlRead(wl, f.eye.xyz, hp, hn, o, float3(rnd(seed), rnd(seed), rnd(seed)) - 0.5, irr))
      L += alb * irr * f.gi.y;
   else if (any(alb > 0.0) && bounce)
   {
      float3 hp2, hn2, alb2, mir2;
      const float3 d2 = cosineDir(hn, rnd(seed), rnd(seed));
      const int pk = int(rnd(seed) * f.params.w);
      const float3 L2 = shadeHit(f, et, tlas, inst, maps, hp + hn * f.shQ.w, d2, 1.0, true, hp2, hn2, alb2, mir2, true, pk, true, float2(rnd(seed), rnd(seed)));
      L += alb * L2 * f.gi.y / (1.0 - clamp(dot(alb2, float3(0.3333)), 0.0, 0.8)); // later bounces as GI's geometric tail
   }
   return L;
}
float rnd(thread uint& s) { s = pcg(s); return float(s) * (1.0 / 4294967296.0); }
// Settle's sample stream (SPEED_PLAN S1.0): Owen-scrambled Sobol after Burley, "Practical Hash-based Owen
// Scrambling" (JCGT 2020), the kind Cycles uses. Each path event (the camera, then every bounce) gets its own 16
// dimensions, read in 4D groups: the sample index is shuffled per pixel and group, each dimension scrambled on its
// own, so pairs (0,1) and (2,3) of a group stay stratified across the pixel's samples. Past 16 in one event: PCG.
// Direction numbers: dimension 0 the identity (a bit reversal), 1..3 from Joe and Kuo's polynomials (s,a,m) (1,0,1) (2,1,1 3) (3,1,1 3 1).
constant uint kSobolNib[3][8][16] = { // each dimension's xor for a hex digit of the index, so 8 steps do the work of 32
   { { 0x00000000u, 0x80000000u, 0xc0000000u, 0x40000000u, 0xa0000000u, 0x20000000u, 0x60000000u, 0xe0000000u, 0xf0000000u, 0x70000000u, 0x30000000u, 0xb0000000u, 0x50000000u, 0xd0000000u, 0x90000000u, 0x10000000u },
     { 0x00000000u, 0x88000000u, 0xcc000000u, 0x44000000u, 0xaa000000u, 0x22000000u, 0x66000000u, 0xee000000u, 0xff000000u, 0x77000000u, 0x33000000u, 0xbb000000u, 0x55000000u, 0xdd000000u, 0x99000000u, 0x11000000u },
     { 0x00000000u, 0x80800000u, 0xc0c00000u, 0x40400000u, 0xa0a00000u, 0x20200000u, 0x60600000u, 0xe0e00000u, 0xf0f00000u, 0x70700000u, 0x30300000u, 0xb0b00000u, 0x50500000u, 0xd0d00000u, 0x90900000u, 0x10100000u },
     { 0x00000000u, 0x88880000u, 0xcccc0000u, 0x44440000u, 0xaaaa0000u, 0x22220000u, 0x66660000u, 0xeeee0000u, 0xffff0000u, 0x77770000u, 0x33330000u, 0xbbbb0000u, 0x55550000u, 0xdddd0000u, 0x99990000u, 0x11110000u },
     { 0x00000000u, 0x80008000u, 0xc000c000u, 0x40004000u, 0xa000a000u, 0x20002000u, 0x60006000u, 0xe000e000u, 0xf000f000u, 0x70007000u, 0x30003000u, 0xb000b000u, 0x50005000u, 0xd000d000u, 0x90009000u, 0x10001000u },
     { 0x00000000u, 0x88008800u, 0xcc00cc00u, 0x44004400u, 0xaa00aa00u, 0x22002200u, 0x66006600u, 0xee00ee00u, 0xff00ff00u, 0x77007700u, 0x33003300u, 0xbb00bb00u, 0x55005500u, 0xdd00dd00u, 0x99009900u, 0x11001100u },
     { 0x00000000u, 0x80808080u, 0xc0c0c0c0u, 0x40404040u, 0xa0a0a0a0u, 0x20202020u, 0x60606060u, 0xe0e0e0e0u, 0xf0f0f0f0u, 0x70707070u, 0x30303030u, 0xb0b0b0b0u, 0x50505050u, 0xd0d0d0d0u, 0x90909090u, 0x10101010u },
     { 0x00000000u, 0x88888888u, 0xccccccccu, 0x44444444u, 0xaaaaaaaau, 0x22222222u, 0x66666666u, 0xeeeeeeeeu, 0xffffffffu, 0x77777777u, 0x33333333u, 0xbbbbbbbbu, 0x55555555u, 0xddddddddu, 0x99999999u, 0x11111111u } },
   { { 0x00000000u, 0x80000000u, 0xc0000000u, 0x40000000u, 0x60000000u, 0xe0000000u, 0xa0000000u, 0x20000000u, 0x90000000u, 0x10000000u, 0x50000000u, 0xd0000000u, 0xf0000000u, 0x70000000u, 0x30000000u, 0xb0000000u },
     { 0x00000000u, 0xe8000000u, 0x5c000000u, 0xb4000000u, 0x8e000000u, 0x66000000u, 0xd2000000u, 0x3a000000u, 0xc5000000u, 0x2d000000u, 0x99000000u, 0x71000000u, 0x4b000000u, 0xa3000000u, 0x17000000u, 0xff000000u },
     { 0x00000000u, 0x68800000u, 0x9cc00000u, 0xf4400000u, 0xee600000u, 0x86e00000u, 0x72a00000u, 0x1a200000u, 0x55900000u, 0x3d100000u, 0xc9500000u, 0xa1d00000u, 0xbbf00000u, 0xd3700000u, 0x27300000u, 0x4fb00000u },
     { 0x00000000u, 0x80680000u, 0xc09c0000u, 0x40f40000u, 0x60ee0000u, 0xe0860000u, 0xa0720000u, 0x201a0000u, 0x90550000u, 0x103d0000u, 0x50c90000u, 0xd0a10000u, 0xf0bb0000u, 0x70d30000u, 0x30270000u, 0xb04f0000u },
     { 0x00000000u, 0xe8808000u, 0x5cc0c000u, 0xb4404000u, 0x8e606000u, 0x66e0e000u, 0xd2a0a000u, 0x3a202000u, 0xc5909000u, 0x2d101000u, 0x99505000u, 0x71d0d000u, 0x4bf0f000u, 0xa3707000u, 0x17303000u, 0xffb0b000u },
     { 0x00000000u, 0x6868e800u, 0x9c9c5c00u, 0xf4f4b400u, 0xeeee8e00u, 0x86866600u, 0x7272d200u, 0x1a1a3a00u, 0x5555c500u, 0x3d3d2d00u, 0xc9c99900u, 0xa1a17100u, 0xbbbb4b00u, 0xd3d3a300u, 0x27271700u, 0x4f4fff00u },
     { 0x00000000u, 0x8000e880u, 0xc0005cc0u, 0x4000b440u, 0x60008e60u, 0xe00066e0u, 0xa000d2a0u, 0x20003a20u, 0x9000c590u, 0x10002d10u, 0x50009950u, 0xd00071d0u, 0xf0004bf0u, 0x7000a370u, 0x30001730u, 0xb000ffb0u },
     { 0x00000000u, 0xe8006868u, 0x5c009c9cu, 0xb400f4f4u, 0x8e00eeeeu, 0x66008686u, 0xd2007272u, 0x3a001a1au, 0xc5005555u, 0x2d003d3du, 0x9900c9c9u, 0x7100a1a1u, 0x4b00bbbbu, 0xa300d3d3u, 0x17002727u, 0xff004f4fu } },
   { { 0x00000000u, 0x80000000u, 0xc0000000u, 0x40000000u, 0x20000000u, 0xa0000000u, 0xe0000000u, 0x60000000u, 0x50000000u, 0xd0000000u, 0x90000000u, 0x10000000u, 0x70000000u, 0xf0000000u, 0xb0000000u, 0x30000000u },
     { 0x00000000u, 0xf8000000u, 0x74000000u, 0x8c000000u, 0xa2000000u, 0x5a000000u, 0xd6000000u, 0x2e000000u, 0x93000000u, 0x6b000000u, 0xe7000000u, 0x1f000000u, 0x31000000u, 0xc9000000u, 0x45000000u, 0xbd000000u },
     { 0x00000000u, 0xd8800000u, 0x25400000u, 0xfdc00000u, 0x59e00000u, 0x81600000u, 0x7ca00000u, 0xa4200000u, 0xe6d00000u, 0x3e500000u, 0xc3900000u, 0x1b100000u, 0xbf300000u, 0x67b00000u, 0x9a700000u, 0x42f00000u },
     { 0x00000000u, 0x78080000u, 0xb40c0000u, 0xcc040000u, 0x82020000u, 0xfa0a0000u, 0x360e0000u, 0x4e060000u, 0xc3050000u, 0xbb0d0000u, 0x77090000u, 0x0f010000u, 0x41070000u, 0x390f0000u, 0xf50b0000u, 0x8d030000u },
     { 0x00000000u, 0x208f8000u, 0x51474000u, 0x71c8c000u, 0xfbea2000u, 0xdb65a000u, 0xaaad6000u, 0x8a22e000u, 0x75d93000u, 0x5556b000u, 0x249e7000u, 0x0411f000u, 0x8e331000u, 0xaebc9000u, 0xdf745000u, 0xfffbd000u },
     { 0x00000000u, 0xa0858800u, 0x914e5400u, 0x31cbdc00u, 0xdbe79e00u, 0x7b621600u, 0x4aa9ca00u, 0xea2c4200u, 0x25db6d00u, 0x855ee500u, 0xb4953900u, 0x1410b100u, 0xfe3cf300u, 0x5eb97b00u, 0x6f72a700u, 0xcff72f00u },
     { 0x00000000u, 0x58800080u, 0xe54000c0u, 0xbdc00040u, 0x79e00020u, 0x216000a0u, 0x9ca000e0u, 0xc4200060u, 0xb6d00050u, 0xee5000d0u, 0x53900090u, 0x0b100010u, 0xcf300070u, 0x97b000f0u, 0x2a7000b0u, 0x72f00030u },
     { 0x00000000u, 0x800800f8u, 0xc00c0074u, 0x4004008cu, 0x200200a2u, 0xa00a005au, 0xe00e00d6u, 0x6006002eu, 0x50050093u, 0xd00d006bu, 0x900900e7u, 0x1001001fu, 0x70070031u, 0xf00f00c9u, 0xb00b0045u, 0x300300bdu } } };
struct Lds { uint i; uint px; uint ev; uint k; uint fb; uint s, v; }; // sample index, pixel hash, event, next dimension, fallback, the 4D group's hash and shuffled index
uint lkPermute(uint x, uint s) { x += s; x ^= x * 0x6c50b47cu; x ^= x * 0xb82f1e52u; x ^= x * 0xc7afe638u; x ^= x * 0x8d22f6e6u; return x; }
uint owenScramble(uint x, uint s) { return reverse_bits(lkPermute(reverse_bits(x), s)); }
float rnd(thread Lds& q)
{
   if (q.k >= 16u) return rnd(q.fb);
   const uint c = q.k & 3u;
   if (c == 0u) { q.s = pcg(q.px ^ pcg((q.ev * 4u + (q.k >> 2)) * 0x9e3779b9u + 1u)); q.v = owenScramble(q.i, q.s); }
   q.k++;
   const uint v = q.v;
   uint x;
   if (c == 0u) x = reverse_bits(v);
   else
   {
      constant uint (&t)[8][16] = kSobolNib[c - 1u];
      x = t[0][v & 15u] ^ t[1][(v >> 4) & 15u] ^ t[2][(v >> 8) & 15u] ^ t[3][(v >> 12) & 15u]
        ^ t[4][(v >> 16) & 15u] ^ t[5][(v >> 20) & 15u] ^ t[6][(v >> 24) & 15u] ^ t[7][v >> 28];
   }
   return float(owenScramble(x, pcg(q.s + c + 1u)) >> 8) * (1.0 / 16777216.0);
}
void ldsEvent(thread Lds& q) { q.ev++; q.k = 0u; }
constant bool kMrt [[function_constant(0)]];
// Row 8.3: false compiles r_fs without its ray paths (no TLAS this frame), a leaner shader for pure raster.
constant bool kRayC [[function_constant(1)]];
constant bool kRay = is_function_constant_defined(kRayC) ? kRayC : true;
// C6: r_fs compiles only the surface features the frame's instances use (SurfaceFeatures in RasterRecords.h); the
// sheen, hair, map and layer paths made the shader slow even for frames that use none of them (bisect: df613773).
constant bool kMapsC [[function_constant(2)]];
constant bool kMaps = is_function_constant_defined(kMapsC) ? kMapsC : true;
constant bool kSheenC [[function_constant(3)]];
constant bool kSheen = is_function_constant_defined(kSheenC) ? kSheenC : true;
constant bool kHairC [[function_constant(4)]];
constant bool kHair = is_function_constant_defined(kHairC) ? kHairC : true;
constant bool kLayersC [[function_constant(5)]]; // clearcoat, subsurface, translucency, iridescence
constant bool kLayers = is_function_constant_defined(kLayersC) ? kLayersC : true;
constant bool kCutC [[function_constant(6)]]; // settle: some objects have an opacity map, tested inside the ray's one walk
constant bool kCut = is_function_constant_defined(kCutC) ? kCutC : false;
constant bool kPlainC [[function_constant(7)]]; // settle: whatever a shadow ray meets (past the holes) blocks it whole
constant bool kPlain = is_function_constant_defined(kPlainC) ? kPlainC : false;
struct FOut { float4 c0 [[color(0)]]; float4 c1 [[color(1), function_constant(kMrt)]]; float4 c2 [[color(2), function_constant(kMrt)]];
             float4 c3 [[color(3), function_constant(kMrt)]];
             uint c4 [[color(4), function_constant(kMrt)]]; }; // c4: instance + 1 (0 = none), so the light history can follow a moving object. c3: normal, distance to the eye (denoiser guides)
// Tonemaps and sRGB (Render3DTonemap.h, shared with GL), same order as the node: 1 ACES, 2 Reinhard, 3 AgX, 4 Neutral.
)" R3D_TONEMAP_SRC R3D_SRGB_SRC R"(
// Material maps as Render 3D's GL path samples them: trilinear, anisotropy 8, the Material's wrap (0 clamp, 1 repeat, 2 mirror).
constexpr sampler kMapC(filter::linear, mip_filter::linear, address::clamp_to_edge, max_anisotropy(8));
constexpr sampler kMapR(filter::linear, mip_filter::linear, address::repeat, max_anisotropy(8));
constexpr sampler kMapM(filter::linear, mip_filter::linear, address::mirrored_repeat, max_anisotropy(8));
float4 mapS(texture2d<float> t, int wrap, float2 uv) { return wrap == 1 ? t.sample(kMapR, uv) : wrap == 2 ? t.sample(kMapM, uv) : t.sample(kMapC, uv); }
float4 mapL(texture2d<float> t, int wrap, float2 uv, float lod) { return wrap == 1 ? t.sample(kMapR, uv, level(lod)) : wrap == 2 ? t.sample(kMapM, uv, level(lod)) : t.sample(kMapC, uv, level(lod)); }
float3 mapLin(float3 c) { return select(pow((c + 0.055) / 1.055, float3(2.4)), c / 12.92, c < float3(0.04045)); }
// Mapping (the Mapping node, as GL's computeMapUv / sampleMap): uv, generated (the mesh box) or object coordinates,
// scaled, rotated and offset; outside uv, the dominant axis picks the plane or triplanar blends all three.
struct MapX { int space; float tri; float3 sc, ro, tr, lo, hi; float brk; int wrap; };
MapX mapX(MatRec m)
{
   MapX x; x.space = int(m.mapSpace + 0.5); x.tri = m.triplanar; x.sc = float3(m.mapScale); x.ro = float3(m.mapRotate); x.tr = float3(m.mapTranslate);
   x.lo = float3(m.boxLo); x.hi = float3(m.boxHi); x.brk = m.breakup; x.wrap = int(m.wrapBump + 0.5) & 3; return x;
}
float3 mapRot(float3 p, float3 r)
{
   const float cx = cos(r.x), sx = sin(r.x), cy = cos(r.y), sy = sin(r.y), cz = cos(r.z), sz = sin(r.z);
   p = float3(p.x, cx * p.y - sx * p.z, sx * p.y + cx * p.z);
   p = float3(cy * p.x + sy * p.z, p.y, -sy * p.x + cy * p.z);
   return float3(cz * p.x - sz * p.y, sz * p.x + cz * p.y, p.z);
}
float3 mapBase(MapX x, float2 uv, float3 lp)
{
   const float3 b = x.space == 1 ? (lp - x.lo) / max(x.hi - x.lo, float3(1e-5)) : x.space == 2 ? lp : float3(uv, 0.0);
   return mapRot(b * x.sc, x.ro) + x.tr;
}
// Linear in b, so it also projects the screen derivatives of the base.
float2 mapUv(MapX x, float3 b, float3 n)
{
   if (x.space == 0) return b.xy;
   const float3 an = abs(n);
   if (an.x >= an.y && an.x >= an.z) return b.yz;
   if (an.y >= an.x && an.y >= an.z) return b.xz;
   return b.xy;
}
float4 tapG(texture2d<float> t, int wrap, float2 uv, float2 gx, float2 gy, float lod)
{
   if (lod >= 0.0) return mapL(t, wrap, uv, lod);
   const gradient2d g(gx, gy);
   return wrap == 1 ? t.sample(kMapR, uv, g) : wrap == 2 ? t.sample(kMapM, uv, g) : t.sample(kMapC, uv, g);
}
float brkHash(float2 p) { return fract(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float brkNoise(float2 p)
{
   const float2 i = floor(p); float2 f = fract(p); f = f * f * (3.0 - 2.0 * f);
   return mix(mix(brkHash(i), brkHash(i + float2(1.0, 0.0)), f.x), mix(brkHash(i + float2(0.0, 1.0)), brkHash(i + float2(1.0, 1.0)), f.x), f.y);
}
// Breakup (texture-repetition hiding after Quilez): a slow noise picks one of 8 offsets of the tile per area, and two
// neighbouring picks blend where the noise crosses between them, so no two tiles repeat side by side.
float4 mapTap(texture2d<float> t, MapX x, float2 uv, float2 gx, float2 gy, float lod)
{
   if (x.brk <= 0.001) return tapG(t, x.wrap, uv, gx, gy, lod);
   const float k = brkNoise(uv * 0.6) * 8.0;
   const float i = floor(k), fk = k - i;
   const float2 oa = sin(float2(3.0, 7.0) * i), ob = sin(float2(3.0, 7.0) * (i + 1.0));
   // A broken-up map tiles by nature: the offsets read past 0..1, so it always repeats.
   const float4 ca = tapG(t, 1, uv + oa, gx, gy, lod), cb = tapG(t, 1, uv + ob, gx, gy, lod);
   const float4 u = mix(ca, cb, smoothstep(0.2, 0.8, fk - 0.1 * dot(ca.rgb - cb.rgb, float3(1.0))));
   return x.brk >= 0.999 ? u : mix(tapG(t, 1, uv, gx, gy, lod), u, x.brk);
}
float2 prj(float3 v, int a) { return a == 0 ? v.yz : a == 1 ? v.xz : v.xy; }
// lod < 0: the raster's screen gradients (bx, by: derivatives of the base); else an explicit level (the tracer).
float4 mapSample(texture2d<float> t, MapX x, float3 b, float3 n, float3 bx, float3 by, float lod)
{
   if (x.space == 0 || x.tri <= 0.001) return mapTap(t, x, mapUv(x, b, n), mapUv(x, bx, n), mapUv(x, by, n), lod);
   const float sharp = 1.0 + (1.0 - x.tri) * 7.0;
   float3 w = pow(max(abs(n), float3(1e-4)), float3(sharp));
   w /= (w.x + w.y + w.z);
   float4 c = float4(0.0);
   for (int a = 0; a < 3; a++) c += mapTap(t, x, prj(b, a), prj(bx, a), prj(by, a), lod) * w[a];
   return c;
}
// The tangent-space sample (GL's applyNormalMap): a normal map, or with bump a grey height map's central differences.
float3 mapTangent(texture2d<float> t, MapX x, bool bump, float strength, float2 uv, float2 gx, float2 gy, float lod)
{
   float3 s;
   if (bump)
   {
      const float2 px = exp2(max(lod, 0.0)) / float2(t.get_width(), t.get_height());
      const float3 lum = float3(0.2126, 0.7152, 0.0722);
      const float hl = dot(mapTap(t, x, uv - float2(px.x, 0.0), gx, gy, lod).rgb, lum), hr = dot(mapTap(t, x, uv + float2(px.x, 0.0), gx, gy, lod).rgb, lum);
      const float hd = dot(mapTap(t, x, uv - float2(0.0, px.y), gx, gy, lod).rgb, lum), hu = dot(mapTap(t, x, uv + float2(0.0, px.y), gx, gy, lod).rgb, lum);
      s = normalize(float3((hl - hr) * 2.0, (hd - hu) * 2.0, 1.0));
   }
   else s = mapTap(t, x, uv, gx, gy, lod).rgb * 2.0 - 1.0;
   s.xy *= strength;
   s.z = max(s.z, 1e-3); // a texel with z <= 0 would flip the surface
   return s;
}
// The normal map and its detail read (the same map at uv * detail scale), whiteout-blended.
float3 mapNormalTS(texture2d<float> t, MapX x, bool bump, float strength, float2 uv, float2 gx, float2 gy, float lod, float dScale, float dStrength)
{
   float3 s = mapTangent(t, x, bump, strength, uv, gx, gy, lod);
   if (dScale > 0.0)
   {
      MapX xd = x; xd.wrap = 1; // the detail always tiles
      const float3 d = mapTangent(t, xd, bump, dStrength, uv * dScale, gx * dScale, gy * dScale, lod);
      s = normalize(float3(s.xy + d.xy, s.z * d.z));
   }
   return s;
}
// Row 4.2: parallax occlusion on a bump (grey height) map. Height 1 is the surface, 0 the deepest; a full step is
// 4 x strength texels deep, the same relief the bump normal reads, so the two agree. The gradients are the
// unshifted uv's, so mips do not jump at the steps.
float pomH(texture2d<float> t, MapX x, float2 uv, float2 gx, float2 gy)
{
   return dot(mapTap(t, x, uv, gx, gy, -1.0).rgb, float3(0.2126, 0.7152, 0.0722));
}
float2 pomMarch(texture2d<float> t, MapX x, float2 uv, float2 gx, float2 gy, float3 vTS, float scale, thread float& hOut)
{
   const float ns = mix(32.0, 8.0, abs(vTS.z)), dl = 1.0 / ns; // more steps at grazing
   const float2 dUv = -vTS.xy / max(vTS.z, 0.1) * scale / ns;
   float layer = 1.0, hc = pomH(t, x, uv, gx, gy), hp = hc;
   float2 c = uv, cp = uv;
   for (int i = 0; i < 32 && hc < layer; i++) { cp = c; hp = hc; c += dUv; layer -= dl; hc = pomH(t, x, c, gx, gy); }
   const float a = hc - layer, b = hp - (layer + dl); // secant between the last two layers
   const float w = a - b > 1e-6 ? a / (a - b) : 0.0;
   hOut = layer + w * dl;
   return mix(c, cp, w);
}
// Light blocked by the relief between the hit and the top: 8 steps toward the light.
float pomShadow(texture2d<float> t, MapX x, float2 c, float h, float2 gx, float2 gy, float3 lTS, float scale)
{
   if (lTS.z <= 0.0 || h >= 0.999) return 1.0;
   const float2 dUv = lTS.xy / max(lTS.z, 0.1) * scale * (1.0 - h) / 8.0;
   float m = 0.0;
   for (int i = 1; i <= 8; i++) m = max(m, pomH(t, x, c + dUv * float(i), gx, gy) - (h + (1.0 - h) * float(i) / 8.0));
   return 1.0 - smoothstep(0.0, 0.05, m);
}
// Industry-standard BSDF helpers: Burley/Heitz anisotropic GGX + Oren-Nayar diffuse roughness
inline void anisoAlphas(float rough, float aniso, thread float& ax, thread float& ay)
{
   const float a = max(0.002, rough * rough);
   const float aspect = sqrt(max(1.0 - 0.9 * abs(aniso), 0.01));
   ax = max(0.001, aniso >= 0.0 ? a / aspect : a * aspect);
   ay = max(0.001, aniso >= 0.0 ? a * aspect : a / aspect);
}
inline void anisoRotate(float3 n, thread float3& t, thread float3& b, float anisoRot)
{
   if (abs(anisoRot) > 1e-4)
   {
      const float rad = anisoRot * 3.14159265;
      const float3 tr = normalize(t * cos(rad) + b * sin(rad));
      b = normalize(cross(n, tr));
      t = tr;
   }
}
inline float ptDAniso(float nH, float tH, float bH, float ax, float ay)
{
   const float d = (tH * tH) / (ax * ax) + (bH * bH) / (ay * ay) + nH * nH;
   return 1.0 / max(3.14159265 * ax * ay * d * d, 1e-7);
}
inline float ptVisAniso(float nV, float tV, float bV, float nL, float tL, float bL, float ax, float ay)
{
   const float lV = nL * sqrt(ax * ax * tV * tV + ay * ay * bV * bV + nV * nV);
   const float lL = nV * sqrt(ax * ax * tL * tL + ay * ay * bL * bL + nL * nL);
   return 0.5 / max(lV + lL, 1e-7);
}
inline float ptG1Aniso(float nW, float tW, float bW, float ax, float ay)
{
   return 2.0 * nW / max(nW + sqrt(ax * ax * tW * tW + ay * ay * bW * bW + nW * nW), 1e-7);
}
inline float3 ggxSampleHVndfAniso(float3 n, float3 t, float3 b, float3 V, float ax, float ay, float u1, float u2)
{
   const float3 Vloc = float3(dot(t, V), dot(b, V), max(dot(n, V), 1e-4));
   const float3 Vh = normalize(float3(ax * Vloc.x, ay * Vloc.y, Vloc.z));
   const float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
   const float3 T1 = lensq > 1e-7 ? float3(-Vh.y, Vh.x, 0.0) * rsqrt(lensq) : float3(1.0, 0.0, 0.0);
   const float3 T2 = cross(Vh, T1);
   const float r = sqrt(u1), phi = 6.2831853 * u2;
   float t1 = r * cos(phi), t2 = r * sin(phi);
   const float s = 0.5 * (1.0 + Vh.z);
   t2 = (1.0 - s) * sqrt(max(1.0 - t1 * t1, 0.0)) + s * t2;
   const float3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0, 1.0 - t1 * t1 - t2 * t2)) * Vh;
   const float3 Hloc = normalize(float3(ax * Nh.x, ay * Nh.y, max(0.0, Nh.z)));
   return normalize(t * Hloc.x + b * Hloc.y + n * Hloc.z);
}
inline float orenNayar(float3 n, float3 V, float3 L, float nV, float nL, float diffRough)
{
   if (diffRough <= 0.0) return 1.0 / 3.14159265;
   const float s = diffRough * diffRough;
   const float A = 1.0 - 0.5 * s / (s + 0.33);
   const float B = 0.45 * s / (s + 0.09);
   const float sDot = dot(L, V) - nL * nV;
   const float t = sDot > 0.0 ? max(nL, nV) : 1.0;
   return (A + B * max(sDot, 0.0) / max(t, 1e-4)) / 3.14159265;
}
inline float coatF0(float ior)
{
   const float r = (max(ior, 1.0001) - 1.0) / (max(ior, 1.0001) + 1.0);
   return r * r;
}
float coatSpec(float nDotH, float nDotV, float nDotL, float vDotH, float r, float cf0 = 0.04)
{
   return distGGX(nDotH, r) * R3D_G2(nDotV, nDotL, r) * (cf0 + (1.0 - cf0) * pow(1.0 - vDotH, 5.0)) / max(4.0 * nDotV * nDotL, 1e-7);
}
// Sheen: Cycles' microfiber lobe (Render3DSheen.h, shared with GL).
)" R3D_SHEEN_MSL R3D_DENOISE_MSL R"(
// Hair: the settle sampler for Render3DHair.h's Chiang fibre BSDF (spliced in at the top).
// Draws wi for hairBsdf at h: a lobe by its share of Ap, its tilted longitudinal lobe, then its azimuthal logistic.
float3 hairSample(float3 wo, float3 T, float3 sa, float bm, float bn, float alpha, float eta, float h, float4 u)
{
   const float sto = clamp(dot(wo, T), -1.0, 1.0), cto = sqrt(max(1.0 - sto * sto, 0.0));
   const float3 X = hairX(wo, T, sto), Y = cross(T, X);
   const float stt = sto / eta, ctt = sqrt(max(1.0 - stt * stt, 1e-4));
   const float etap = sqrt(max(eta * eta - sto * sto, 0.0)) / max(cto, 1e-4);
   const float sgt = clamp(h / etap, -1.0, 1.0), cgt = sqrt(max(1.0 - sgt * sgt, 0.0));
   const float go = asin(clamp(h, -1.0, 1.0)), gt = asin(sgt);
   const float3 tr = exp(-sa * (2.0 * cgt / ctt));
   const float fr = hairFresnel(cto * sqrt(max(1.0 - h * h, 0.0)), eta);
   const float3 a0 = float3(fr), a1 = (1.0 - fr) * (1.0 - fr) * tr, a2 = a1 * tr * fr;
   const float3 a3 = a2 * tr * fr / max(float3(1.0) - tr * fr, float3(1e-4));
   const float3 lw = float3(0.2126, 0.7152, 0.0722);
   float4 ap = float4(dot(a0, lw), dot(a1, lw), dot(a2, lw), dot(a3, lw)); ap /= max(ap.x + ap.y + ap.z + ap.w, 1e-6);
   const int p = u.x < ap.x ? 0 : u.x < ap.x + ap.y ? 1 : u.x < ap.x + ap.y + ap.z ? 2 : 3;
   const float v0 = hairV0(bm), s = hairS(bn);
   float v = p == 0 ? v0 : p == 1 ? 0.25 * v0 : 4.0 * v0;
   const float ta = p == 0 ? -2.0 * alpha : p == 1 ? alpha : p == 2 ? 4.0 * alpha : 0.0;
   const float stp = sto * cos(ta) + cto * sin(ta), ctp = abs(cto * cos(ta) - sto * sin(ta));
   const float u1 = max(u.y, 1e-5);
   const float ct = 1.0 + v * log(u1 + (1.0 - u1) * exp(-2.0 / v)), st = sqrt(max(1.0 - ct * ct, 0.0));
   const float sti = clamp(-ct * stp + st * cos(6.2831853 * u.z) * ctp, -1.0, 1.0), cti = sqrt(max(1.0 - sti * sti, 0.0));
   float phi;
   if (p < 3)
   {
      const float lo = hairCdf(-3.14159265, s), k = hairCdf(3.14159265, s) - lo;
      const float x = -s * log(1.0 / max(u.w * k + lo, 1e-7) - 1.0);
      phi = hairPhi(float(p), go, gt) + clamp(x, -3.14159265, 3.14159265);
   }
   else phi = 6.2831853 * u.w;
   return normalize(T * sti + (X * cos(phi) + Y * sin(phi)) * cti);
}

// ---- Half-res RT shadows (C18): vis_fs traces one shadow ray per light (aim.w = channel) at full-res pixel 2q
// from the depth prepass; r_fs takes the 2x2 texels around it that lie on its surface (distance within 2%), and
// traces its own ray where none does (silhouettes, thin parts) or where they disagree (shadow edges stay full-res).
// Fog (rows 5.3, 5.4): the part of o + d t, t in [0, tmax], inside the box lo..hi, and the Henyey-Greenstein phase
// (c the cosine between the light's travel before and after the scatter).
float2 boxSpan(float3 lo, float3 hi, float3 o, float3 d, float tmax)
{
   const float3 inv = 1.0 / select(d, float3(1e-12), abs(d) < 1e-12);
   const float3 a = (lo - o) * inv, c = (hi - o) * inv;
   const float3 l = min(a, c), h = max(a, c);
   return float2(max(max(l.x, l.y), max(l.z, 0.0)), min(min(h.x, h.y), min(h.z, tmax)));
}
// Row 4.1: the medium's shape. fall 0 fills the box evenly; 1 is a soft puff, density falling linearly from the box's
// centre to nothing on the ellipsoid inside its faces (Blender's spherical Gradient on the box's object coordinates).
float fogShape(float3 lo, float3 hi, float fall, float3 p)
{
   if (fall <= 0.0) return 1.0;
   const float3 c = 0.5 * (lo + hi), h = max(0.5 * (hi - lo), float3(1e-4));
   return mix(1.0, max(1.0 - length((p - c) / h), 0.0), fall);
}
// Optical depth along o + d t over the span s, sig the peak extinction: exact for an even box, else 16 midpoints.
float fogDepth(float3 lo, float3 hi, float fall, float sig, float3 o, float3 d, float2 s)
{
   const float len = max(s.y - s.x, 0.0);
   if (fall <= 0.0 || len <= 0.0) return sig * len;
   const float st = len / 16.0; float acc = 0.0;
   for (int k = 0; k < 16; k++) acc += fogShape(lo, hi, fall, o + d * (s.x + (float(k) + 0.5) * st));
   return sig * acc * st;
}
struct VisU { float4x4 invVP; float4 info; float4 fog; float4 fogC; float4 fogLo; float4 fogHi; float4x4 prevVP; float4 fogHist; }; // info: full width, height; fog as PtU's; fogHist: valid, blend, camMoved, _
struct VisOut { float4 v [[color(0)]]; float2 d [[color(1)]]; float4 fg [[color(2)]]; float4 fe [[color(3)]]; }; // fg: fog in-scatter (rgb) and transmittance (a) along the view; fe: the fog's light on the surface (mean radiance over its hemisphere)
float3 visWp(constant VisU& u, depth2d<float> dt, int2 px)
{
   const float z = dt.read(uint2(px));
   const float2 ndc = float2(2.0 * (float(px.x) + 0.5) / u.info.x - 1.0, 2.0 * (float(px.y) + 0.5) / u.info.y - 1.0);
   const float4 pw = u.invVP * float4(ndc, z * 2.0 - 1.0, 1.0);
   return pw.xyz / pw.w;
}
// Row 5.6: in an even box, sigma x the integral over one step [pa, pb] (length st, view optical depth odA at pa) of
// exp(-(view depth + kb x depth toward the light along ld)), both depths taken as linear over the step.
float fogSeg(constant VisU& u, float sig, float st, float odA, float3 pa, float3 pb, float3 ld, float kb = 1.0)
{
   const float2 sa = boxSpan(u.fogLo.xyz, u.fogHi.xyz, pa, ld, 1e4), sb = boxSpan(u.fogLo.xyz, u.fogHi.xyz, pb, ld, 1e4);
   const float Da = kb * sig * max(sa.y - sa.x, 0.0), Db = kb * sig * max(sb.y - sb.x, 0.0);
   const float m = sig + (Db - Da) / max(st, 1e-6);
   return sig * exp(-(odA + Da)) * (abs(m * st) > 1e-4 ? (1.0 - exp(-m * st)) / m : st);
}
// Row 5.6: the share of the light the fog scatters that scatters again before it leaves the box (one scattering
// order to the next): albedo x (1 - exp(-sigma D)), D the box's mean chord 4V/S (a wide slab keeps its sideways
// light, a small box loses it; a puff's mean density about a fifth of its peak). Grey: the albedo's mean.
float fogKeep(constant VisU& u)
{
   const float3 e = max(u.fogHi.xyz - u.fogLo.xyz, float3(1e-3));
   const float D = 2.0 * e.x * e.y * e.z / (e.x * e.y + e.y * e.z + e.z * e.x);
   return dot(u.fogC.xyz, float3(1.0 / 3.0)) * (1.0 - exp(-u.fog.x * mix(1.0, 0.2, u.fog.z) * D));
}
// Row 5.6: light scattered toward -d by the fog along o + d t over the span sp (jittered stratified steps), before the
// albedo: sun, point, spot and area lights (falloff, cone, area facing as the surface shading; IES not) through the
// fog to the light, plus the skylight from above. A light's multiple scattering as three octaves (Wrenninge's
// approximation): octave n has the extinction toward the light and the phase's g each scaled by 1/2^n, so light that
// has scattered again goes deeper into the fog and leaves more evenly, and weighs r^n, r the share of scattered
// light the box keeps (fogKeep); the last octave carries the series' tail. Still only where the light reaches (a
// closed room's shaft does not flood the room). shadows: one RT shadow ray a light a step (the shafts);
// without, geometry does not block.
float3 fogInScatter(constant VisU& u, constant FrameU& f, constant RTArgs& rtArgs, constant RInst* instInfo, float3 o, float3 d,
                    float2 sp, int steps, float jit, bool shadows, thread float& od)
{
   const float sig = u.fog.x, st = (sp.y - sp.x) / float(steps);
   const float3 amb = f.horizon.xyz * f.params.z;
   // An even box: the sun's and the sky's light along each step is integrated exactly (the view's and the light's
   // optical depth both run linearly over the step), so only the shadow test is a point sample: no step noise where
   // nothing casts a shadow (open haze, the sky behind it).
   const bool even = u.fog.z <= 0.0;
   const float r = fogKeep(u);
   const float ow[3] = { 1.0, r, r * r / max(1.0 - r, 0.05) };
   float3 In = float3(0.0), Ia = float3(0.0); od = 0.0;
   for (int k = 0; k < 8; k++)
   {
      if (k >= steps) break;
      const float t = sp.x + (float(k) + jit) * st;
      const float3 p = o + d * t;
      const float dk = fogShape(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, p); // row 4.1: density here, 1 in an even box
      const float Tv = exp(-(od + sig * dk * jit * st));
      od += sig * dk * st;
      if (dk <= 0.0) continue;
      const float3 pa = o + d * (sp.x + float(k) * st), pb = pa + d * st;
      const float odA = sig * float(k) * st;
      // Skylight scattered in (row 4.1): the world's horizon colour, through the fog above this point.
      if (even) Ia += amb * fogSeg(u, sig, st, odA, pa, pb, float3(0.0, 1.0, 0.0));
      else
      {
         const float3 a = dk * Tv * amb * exp(-fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, sig, p, float3(0.0, 1.0, 0.0),
                                                   boxSpan(u.fogLo.xyz, u.fogHi.xyz, p, float3(0.0, 1.0, 0.0), 1e4)));
         In += a;
      }
      for (int i = 0; i < 8 && i < int(f.params.w); i++)
      {
         constant LightU& L = f.lights[i];
         const int type = int(L.vec.w);
         if (type == 3 || L.aim.w < -1.5) continue;
         float3 ld; float tmax = 1e4, atten = 1.0;
         if (type == 1 || type == 4 || type == 5)
         {
            const float3 tl = L.vec.xyz - p; const float dist = length(tl);
            ld = tl / max(dist, 1e-4); tmax = max(dist - 0.01, 0.0);
            atten = lightFalloff(dist, L.terms.z);
            if (L.terms.w > 0.0 && dist > L.terms.w) atten = 0.0;
            if (type == 4)
            {
               const float cosCur = spotCos(-ld, L.aim.xyz, L.spot.x), cosOuter = cos(abs(L.spot.x) * 0.017453292);
               const float smoothW = (1.0 - cosOuter) * L.spot.y;
               float sa = cosCur > cosOuter ? cosCur : 0.0;
               if (smoothW > 0.0) sa *= smoothstep(0.0, smoothW, cosCur - cosOuter);
               atten *= sa;
            }
            if (type == 5) { const float cl = dot(-ld, L.aim.xyz); atten *= max(cl, 0.0) * areaSpreadK(L.spot.y, cl); }
         }
         else ld = normalize(L.vec.xyz);
         if (atten <= 0.0) continue;
         if (shadows && L.color.w < 0.5 && shadowT(rtArgs.tlas, instInfo, false, p, ld, tmax, shLink(L, i)) < 0.5) continue;
         if (even && (type == 0 || type == 2))
         {
            for (int n = 0; n < 3; n++)
            {
               const float kb = exp2(-float(n));
               Ia += ow[n] * fogSeg(u, sig, st, odA, pa, pb, ld, kb) * hgPhase(dot(ld, d), u.fog.y * kb) * L.color.xyz * L.terms.x;
            }
            continue;
         }
         const float2 ss = boxSpan(u.fogLo.xyz, u.fogHi.xyz, p, ld, tmax);
         const float Dl = fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, sig, p, ld, ss);
         for (int n = 0; n < 3; n++)
         {
            const float kb = exp2(-float(n));
            In += ow[n] * dk * Tv * atten * exp(-kb * Dl) * hgPhase(dot(ld, d), u.fog.y * kb) * L.color.xyz * L.terms.x;
         }
      }
   }
   return In * (sig * st) + Ia;
}
fragment VisOut vis_fs(SkyOut in [[stage_in]], constant VisU& u [[buffer(0)]], constant FrameU& f [[buffer(1)]],
                       constant RTArgs& rtArgs [[buffer(3)]], constant RInst* instInfo [[buffer(4)]], depth2d<float> dt [[texture(0)]],
                       texture2d<float> prevFg [[texture(1)]], texture2d<float> prevFe [[texture(2)]], texture2d<float> prevVd [[texture(3)]])
{
   VisOut o; o.v = float4(1.0); o.d = float2(-1.0, 0.0); o.fg = float4(0.0, 0.0, 0.0, 1.0); o.fe = float4(0.0);
   const int W = int(u.info.x), H = int(u.info.y);
   const int2 px = int2(in.pos.xy) * 2;
   if (px.x >= W || px.y >= H) return o;
   const float jit = fract(52.9829189 * fract(0.06711056 * float(px.x) + 0.00583715 * float(px.y)) + 0.61803399 * f.gi.z);
   if (u.fog.x > 0.0)
   {
      // Row 5.4: single scattering along the view through the fog box, 8 jittered steps, one RT shadow ray a light
      // each (the shafts); each light's own path through the fog dims it. r_fs blends this as col * a + rgb.
      const float z = dt.read(uint2(px));
      const float3 e = f.eye.xyz;
      const float2 ndc = float2(2.0 * (float(px.x) + 0.5) / u.info.x - 1.0, 2.0 * (float(px.y) + 0.5) / u.info.y - 1.0);
      const float4 pf = u.invVP * float4(ndc, 1.0, 1.0);
      const float3 vd = normalize(pf.xyz / pf.w - e);
      const float2 sp = boxSpan(u.fogLo.xyz, u.fogHi.xyz, e, vd, z >= 1.0 ? 1e4 : distance(visWp(u, dt, px), e));
      if (sp.y > sp.x)
      {
         float od;
         const float3 In = fogInScatter(u, f, rtArgs, instInfo, e, vd, sp, 8, jit, true, od);
         o.fg = float4(In * u.fogC.xyz, exp(-(u.fog.z > 0.0 ? od : u.fog.x * (sp.y - sp.x))));
      }
   }
   if (dt.read(uint2(px)) >= 1.0)
   {
      if (u.fog.x > 0.0 && u.fogHist.x > 0.5 && u.fogHist.z < 0.5 && prevFg.get_width() > 1)
      {
         const uint2 hq = uint2(in.pos.xy);
         if (prevVd.read(hq).x < 0.0)
            o.fg = mix(prevFg.read(hq), o.fg, clamp(u.fogHist.y, 0.05, 1.0));
      }
      return o;
   }
   const float3 p = visWp(u, dt, px);
   const int2 ax = int2(min(px.x + 1, W - 1), px.y), bx = int2(max(px.x - 1, 0), px.y);
   const int2 ay = int2(px.x, min(px.y + 1, H - 1)), by = int2(px.x, max(px.y - 1, 0));
   const float3 pax = visWp(u, dt, ax), pbx = visWp(u, dt, bx), pay = visWp(u, dt, ay), pby = visWp(u, dt, by);
   const float3 dx = distance(pax, p) < distance(pbx, p) ? pax - p : p - pbx;
   const float3 dy = distance(pay, p) < distance(pby, p) ? pay - p : p - pby;
   float3 n = cross(dx, dy);
   n = dot(n, n) > 1e-20 ? normalize(n) : normalize(f.eye.xyz - p);
   if (dot(n, f.eye.xyz - p) < 0.0) n = -n;
   o.d = float2(distance(p, f.eye.xyz), 0.0);
   if (u.fog.x > 0.0)
   {
      // Row 5.6: the fog's own light on this surface (the light it scatters back, a slab of haze lighting the ground
      // under it): 4 cosine-weighted rays over the hemisphere, 4 steps each through the box, shadowed (a closed room's walls keep
      // the sun off most of its fog); r_fs
      // adds base x this as diffuse ambient. Steps stop 4 mean free paths out, where nothing more comes back.
      const float3 tx = abs(n.y) < 0.99 ? normalize(cross(n, float3(0.0, 1.0, 0.0))) : float3(1.0, 0.0, 0.0), ty = cross(n, tx);
      float3 Lf = float3(0.0); float Ts = 0.0;
      for (int r = 0; r < 4; r++)
      {
         const float u1 = fract((float(r) + jit) * 0.25 + 0.37 * jit), u2 = fract(float(r) * 0.61803399 + jit);
         const float rr = sqrt(u1), ph = 6.2831853 * u2;
         const float3 rd = normalize(tx * (rr * cos(ph)) + ty * (rr * sin(ph)) + n * sqrt(max(1.0 - u1, 0.0)));
         const float3 ro = p + n * f.shQ.w;
         float2 sp = boxSpan(u.fogLo.xyz, u.fogHi.xyz, ro, rd, 1e4);
         // The fog only up to the first surface this way (a ball next to the floor hides the fog behind it).
         const float th = hitDist(rtArgs.tlas, ro, rd, 1e4);
         // The sky through the whole box; a surface's bounce (the GI) through the fog between it and here.
         Ts += exp(-fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, u.fog.x, ro, rd, float2(sp.x, min(sp.y, th))));
         if (th < 1e4) o.d.y += 0.25;
         sp.y = min(min(sp.y, th), sp.x + 4.0 / u.fog.x);
         if (sp.y <= sp.x) continue;
         float od;
         Lf += fogInScatter(u, f, rtArgs, instInfo, ro, rd, sp, 4, fract(jit + 0.5 * float(r)), true, od) * u.fogC.xyz;
      }
      o.fe = float4(Lf * 0.25, Ts * 0.25); // a: how much of the sky's and the bounce's light reaches the surface; d.y: the share of rays that met geometry
   }
   if (u.fog.x > 0.0 && u.fogHist.x > 0.5 && prevFg.get_width() > 1)
   {
      const int2 hsz = int2(prevFg.get_width(), prevFg.get_height());
      const float curD = o.d.x;
      const float4 prevC = u.prevVP * float4(p, 1.0);
      if (prevC.w > 1e-4)
      {
         const float2 puv = (prevC.xy / prevC.w) * 0.5 + 0.5;
         if (puv.x >= 0.0 && puv.x < 1.0 && puv.y >= 0.0 && puv.y < 1.0)
         {
            const uint2 pq = uint2(clamp(int2(puv * float2(hsz)), int2(0), hsz - 1));
            const float prevD = prevVd.read(pq).x;
            if (prevD >= 0.0 && abs(prevD - curD) <= 0.08 * max(curD, 0.2) + 0.05)
            {
               const float a = clamp(u.fogHist.y, 0.05, 1.0);
               o.fg = mix(prevFg.read(pq), o.fg, a);
               o.fe = mix(prevFe.read(pq), o.fe, a);
            }
         }
      }
   }
   const int count = int(f.params.w);
   for (int i = 0; i < 8; i++)
   {
      if (i >= count) break;
      constant LightU& L = f.lights[i];
      if (L.aim.w < -0.5 || L.color.w > 0.5) continue;
      const int ch = min(int(L.aim.w + 0.5), 3);
      const int type = int(L.vec.w);
      float3 ld; float tmax = 1e4;
      if (type == 1 || type == 4) { const float3 tl = L.vec.xyz - p; const float dist = length(tl); ld = tl / max(dist, 1e-4); tmax = max(dist - 0.01, 0.0); }
      else ld = normalize(L.vec.xyz);
      if (type == 1 || type == 4) { if (shadowT(rtArgs.tlas, instInfo, false, p + n * f.shQ.w, ld, tmax, shLink(L, i)) < 0.5) o.v[ch] = 0.0; }
      else o.v[ch] = sunVis(rtArgs.tlas, instInfo, false, p + n * f.shQ.w, ld, (type == 0 || type == 2) ? L.spot.x : 0.0, float2(px), shLink(L, i));
      if (u.fog.x > 0.0) { const float2 ss = boxSpan(u.fogLo.xyz, u.fogHi.xyz, p, ld, tmax); o.v[ch] *= exp(-fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, u.fog.x, p, ld, ss)); } // row 5.4: the light crosses the fog
   }
   return o;
}
float upVis(texture2d<float> vt, texture2d<float> vd, float2 pos, float dist, int ch)
{
   const int2 p = int2(pos);
   const int2 qb = p / 2;
   const float2 fw = float2(p - qb * 2) * 0.5;
   const int2 sz = int2(vt.get_width(), vt.get_height());
   float acc = 0.0, ws = 0.0, lo = 1.0, hi = 0.0;
   for (int j = 0; j < 2; j++)
      for (int i = 0; i < 2; i++)
      {
         const float bw = (i == 1 ? fw.x : 1.0 - fw.x) * (j == 1 ? fw.y : 1.0 - fw.y);
         if (bw <= 0.0) continue;
         const uint2 q = uint2(min(qb + int2(i, j), sz - 1));
         const float dq = vd.read(q).x;
         if (dq < 0.0 || abs(dq - dist) > 0.02 * dist) continue;
         const float v = vt.read(q)[ch];
         acc += bw * v; ws += bw; lo = min(lo, v); hi = max(hi, v);
      }
   return (ws < 0.2 || hi - lo > 0.5) ? -1.0 : acc / ws; // a shadow edge between the texels: trace this pixel

}
// Row 5.6: a half-res fog texel set (vis_fs) at a full-res pixel `dist` from the eye, a 3x3 box against its noise
// that takes only texels on the same surface (distance within 5%): a sphere's fog does not bleed onto the floor
// behind it as a halo. With none alike, the nearest texel. The box is a tent centred on this pixel's own spot in
// the half-res grid (radius 1.5 texels), so two neighbouring pixels do not share one box: no 2-pixel stair steps
// along a shaft's edge.
float4 fogTap(texture2d<float> t, texture2d<float> vd, float2 pos, float dist, thread float& bs)
{
   const float2 c = pos * 0.5 - 0.5;
   const int2 q0 = int2(floor(c)) - 1, fs = int2(t.get_width(), t.get_height());
   float4 a = float4(0.0); float ws = 0.0;
   for (int j = 0; j < 4; j++)
      for (int i = 0; i < 4; i++)
      {
         const int2 qi = q0 + int2(i, j);
         const float2 dd = abs(float2(qi) - c);
         const float w = max(1.5 - dd.x, 0.0) * max(1.5 - dd.y, 0.0);
         if (w <= 0.0) continue;
         const uint2 cc = uint2(clamp(qi, int2(0), fs - 1));
         const float2 dq = vd.read(cc).xy;
         if (dq.x < 0.0 || abs(dq.x - dist) > 0.05 * dist) continue;
         a += w * t.read(cc); bs += w * dq.y; ws += w;
      }
   if (ws > 0.0) { bs /= ws; return a / ws; }
   const uint2 c0 = uint2(clamp(int2(pos) / 2, int2(0), fs - 1));
   bs = vd.read(c0).y;
   return t.read(c0);
}
#ifndef SSS_K
#define SSS_K 4.0
#endif
// Row 4.2: a point or spot light's IES factor toward d (unit, from the light), its table (engine/Ies.h: 32 vertical x
// 16 horizontal, [h * 32 + v]) at row - 1 after the `count` lights in LL; row 0 = none. Vertical 0 = along the aim;
// horizontal as Cycles on a light Blender points with track-to (-Z at the target, Y up): 0 = -(aim x right), the side
// away from world up, 90 = right = cross(up, aim) (measured on Blender 5.2).
float iesK(constant LightU* LL, int count, float row, float3 axis, float3 d)
{
   if (row < 0.5) return 1.0;
   constant float* T = (constant float*)(LL + count) + (int(row + 0.5) - 1) * 512;
   const float th = acos(clamp(dot(d, axis), -1.0, 1.0)) * (31.0 / 3.14159265);
   float3 r = cross(float3(0.0, 1.0, 0.0), axis);
   r = dot(r, r) < 1e-4 ? float3(1.0, 0.0, 0.0) : normalize(r);
   float ph = atan2(dot(d, r), -dot(d, cross(axis, r))) * (16.0 / 6.28318531);
   if (ph < 0.0) ph += 16.0;
   const int v0 = min(int(th), 30), h0 = int(ph) & 15, h1 = (h0 + 1) & 15;
   const float fv = th - float(v0), fh = ph - floor(ph);
   const float a = mix(T[h0 * 32 + v0], T[h0 * 32 + v0 + 1], fv), b = mix(T[h1 * 32 + v0], T[h1 * 32 + v0 + 1], fv);
   return max(mix(a, b, fh), 0.0);
}
#ifndef SSS_D
#define SSS_D 1.0
#endif
fragment FOut r_fs(VOut in [[stage_in]], constant FrameU& f [[buffer(1)]], constant InstU& m [[buffer(2)]],
                     depth2d<float> sm [[texture(0)]], constant RTArgs& rtArgs [[buffer(3)]],
                     constant RInst* instInfo [[buffer(4)]], texture2d<float> et [[texture(9)]],
                     texture2d<float> visT [[texture(7)]], texture2d<float> visD [[texture(8)]], texture2d<float> visF [[texture(6)]],
                     array<texture2d<float>, 64> maps [[texture(10)]], uint prim [[primitive_id]], texture2d<float> visE [[texture(80)]],
                     constant LightU* LL [[buffer(6)]], constant uint* CL [[buffer(7)]], bool frontF [[front_facing]])
{
   float3 n = normalize(in.n);
   if (!frontF) n = -n; // a flat mesh's back side (drawn without culling), as GL's uTwoSided
   float3 base = float3(m.mat.base) * in.tint;
   float metalIn = m.mat.metallic, roughIn = m.mat.roughness;
   // Hair: from triangle shc.w on (a Fur mesh's strands; the skin keeps the material). The vertex normal is the strand.
   const bool hairM = kHair && m.mat.hairRadialNeg < 0.0 && float(prim) >= m.mat.hairFrom;
   const bool strandPx = kHair && m.mat.strandFrom > 0.5 && float(prim) >= m.mat.strandFrom - 1.0; // row 5.2
   if (hairM) { base = hairAlbedo(float3(m.mat.hairSigma), -m.mat.hairRadialNeg); metalIn = 0.0; }
   const int wrapM = int(m.mat.wrapBump + 0.5) & 3;
   // Every derivative first, in uniform control flow, before any map read or cutout.
   const MapX mx = mapX(m.mat);
   float3 mb = mapBase(mx, in.uv, in.lp);
   const float3 mbx = dfdx(mb), mby = dfdy(mb);
   const float3 dp1 = dfdx(in.wp), dp2 = dfdy(in.wp);
   const float2 shDu1 = dfdx(in.uv), shDu2 = dfdy(in.uv);
   const float3 dnx = dfdx(in.n), dny = dfdy(in.n);
   const float3 nP = n; // the projection's normal (triplanar weights, dominant plane)
   // Row 4.2: a bump map on uv marches the view ray through its relief; every map then reads at the hit.
   float pomHt = 1.0, pomScale = 0.0;
   float3 pomT = float3(0.0), pomB = float3(0.0);
#ifndef R3D_AB_NOPOM
   if (kMaps && m.mat.mapNormal > 0.5 && (int(m.mat.wrapBump + 0.5) & 4) != 0 && mx.space == 0 && mx.brk <= 0.001 && !hairM)
   {
      texture2d<float> ht = maps[int(m.mat.mapNormal) - 1];
      const float2 tsz = float2(ht.get_width(), ht.get_height());
      const float rho = max(length(mbx.xy * tsz), length(mby.xy * tsz));
      pomScale = 4.0 * m.mat.normalStrength / tsz.x * (1.0 - smoothstep(4.0, 8.0, rho)); // far: the bump normal carries it
      const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
      float3 t = dp2perp * mbx.x + dp1perp * mby.x, bt = dp2perp * mbx.y + dp1perp * mby.y;
      const float3 V = normalize(f.eye.xyz - in.wp);
      if (pomScale > 1e-6 && max(dot(t, t), dot(bt, bt)) > 1e-12 && dot(V, n) > 0.0)
      {
         t = normalize(t); bt = normalize(bt);
         mb.xy = pomMarch(ht, mx, mb.xy, mbx.xy, mby.xy, float3(dot(V, t), dot(V, bt), dot(V, n)), pomScale, pomHt);
         pomT = t; pomB = bt;
      }
      else pomScale = 0.0;
   }
#endif
#define MAPR(slot) mapSample(maps[int(slot) - 1], mx, mb, nP, mbx, mby, -1.0)
   if (kMaps && m.mat.mapAlbedo > 0.5) base *= mapLin(MAPR(m.mat.mapAlbedo).rgb);
   if (kMaps && m.mat.mapRoughness > 0.5) roughIn *= MAPR(m.mat.mapRoughness).r;
   if (kMaps && m.mat.mapMetallic > 0.5) metalIn *= MAPR(m.mat.mapMetallic).r;
   const float aoV = kMaps && m.mat.mapAo > 0.5 ? MAPR(m.mat.mapAo).r : 1.0;
   const float3 emMap = kMaps && m.mat.mapEmission > 0.5 ? mapLin(MAPR(m.mat.mapEmission).rgb) : float3(1.0);
   const float shW = kSheen ? m.mat.sheen * (kMaps && m.mat.mapSheen > 0.5 ? MAPR(m.mat.mapSheen).r : 1.0) : 0.0;
   const float shMax = shW * maxc(float3(m.mat.sheenColor));
   float alpha = 1.0 - m.mat.clear;
   if (kMaps && m.mat.mapOpacity > 0.5) alpha *= MAPR(m.mat.mapOpacity).r;
   const float ccW = kLayers ? m.mat.coat * (kMaps && m.mat.mapCoat > 0.5 ? MAPR(m.mat.mapCoat).r : 1.0) : 0.0;
   const float transMap = kMaps && m.mat.mapTransmission > 0.5 ? MAPR(m.mat.mapTransmission).r : 1.0;
   const float specMap = kMaps && m.mat.mapSpecular > 0.5 ? MAPR(m.mat.mapSpecular).r : 1.0;
#undef MAPR
#if FLD_MAT_ANY
   // Field material program (row 1.3): after the maps, before the cut; it replaces what it writes. Its normal and
   // height bend n after the normal map; height derivatives are taken here, before any discard.
   float3 fldEmD = float3(0.0), fldNrm = float3(0.0, 0.0, 1.0);
   float2 fldDh = float2(0.0);
   const float2 fldDuv1 = dfdx(in.uv), fldDuv2 = dfdy(in.uv);
   if (abs(m.mat.program) > 0.5)
   {
      FldMat o;
      const float3 em0 = float3(m.mat.emission) * emMap;
      o.base = base; o.roughness = roughIn; o.metallic = metalIn; o.normal = float3(0.0, 0.0, 1.0); o.height = 0.0;
      o.emission = em0; o.opacity = alpha; o.mask = 1.0;
      o.prm0 = float4(m.mat.p0, m.mat.p1, m.mat.p2, m.mat.p3); o.prm1 = float4(m.mat.p4, m.mat.p5, m.mat.p6, m.mat.p7); o.prm2 = float4(m.mat.p8, m.mat.p9, m.mat.p10, m.mat.p11); o.prm3 = float4(m.mat.p12, m.mat.p13, m.mat.p14, m.mat.p15);
      fldMatDispatch(int(abs(m.mat.program) + 0.5), o, in.lp, normalize(in.n), in.uv, f.fld.x, in.wp, normalize(f.eye.xyz - in.wp), float4(dot(in.n, f.eye.xyz - in.wp) < 0.0 ? 1.0 : 0.0, in.orand, in.cw.x, in.cw.y), float4(in.cw.z, 0.0, 0.0, 0.0), maps, float4(m.mat.fimg0, m.mat.fimg1, m.mat.fimg2, m.mat.fimg3), -1.0);
      fldDh = float2(dfdx(o.height), dfdy(o.height));
      base = o.base; roughIn = o.roughness; metalIn = o.metallic; fldEmD = o.emission - em0; alpha = o.opacity;
      fldNrm = o.normal;
      if (o.mask < 0.5) discard_fragment();
   }
#endif
   if (alpha < 1.0)
   {
      // A cutoff cuts below it; without one, opacity is a coverage the frames average (a per-pixel threshold).
      uint as = pcg(uint(in.pos.x) * 7919u + 104729u * uint(in.pos.y)) ^ pcg(uint(f.gi.z) * 977u + 5u);
      if (alpha < (m.mat.alphaCutoff > 0.0 ? m.mat.alphaCutoff : rnd(as))) discard_fragment();
   }
   if (m.mat.microKind > 0.5 && !hairM)
   {
      // Solid grain, as the tracer's; a pixel here covers what the derivatives say.
      const float4 mc = microApply(n, roughIn, int(m.mat.microKind + 0.5), m.mat.microSize, m.mat.microStrength, m.normalM[0].xyz, m.normalM[1].xyz, m.normalM[2].xyz,
                                   in.lp, sqrt(max(length(cross(dp1, dp2)), 1e-20)), frontF ? 1.0 : -1.0);
      n = mc.xyz; roughIn = mc.w;
   }
   const float metal = clamp(metalIn, 0.0, 1.0);
   // Specular anti-aliasing (Kaplanyan / Tokuyoshi): where the normal turns faster than a pixel (waves at the horizon),
   // the lobe widens by that variance, so a glitter path reads as one column instead of flickering sparkles.
   const float nVar = min(2.0 * 0.25 * (dot(dnx, dnx) + dot(dny, dny)), 0.18);
   const float rough = sqrt(clamp(sqrt(clamp(roughIn * roughIn * roughIn * roughIn + nVar, 0.0, 1.0)), 0.045 * 0.045, 1.0));
   const float3 viewDir = normalize(f.eye.xyz - in.wp);
   // Two-sided: the back of an open surface (a sail, a leaf) shades with the normal on the side we see, as Cycles
   // does; else it takes the far side's light and its shadow rays start on that side. The geometric normal decides,
   // so smooth normals that tip away at a silhouette are left alone.
   float3 gN = cross(dp1, dp2);
   if (dot(gN, gN) > 1e-20) { gN = normalize(gN); if (dot(gN, viewDir) < 0.0) gN = -gN; if (dot(n, gN) < 0.0) n = -n; }
   // The ribbon's face toward us carries what is not along the strand.
   const float3 hT = normalize(in.n);
   if (hairM && dot(gN, gN) > 0.5) n = gN;
   if (kMaps && m.mat.mapNormal > 0.5 && !hairM)
   {
      // GL's cotangent frame from screen derivatives of position and the mapped uv (Schuler), then the tangent-space sample.
      const float2 muv = mapUv(mx, mb, nP), duv1 = mapUv(mx, mbx, nP), duv2 = mapUv(mx, mby, nP);
      const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
      float3 t = dp2perp * duv1.x + dp1perp * duv2.x, bt = dp2perp * duv1.y + dp1perp * duv2.y;
      if (max(dot(t, t), dot(bt, bt)) > 1e-12) { t = normalize(t); bt = normalize(bt); }
      else { t = abs(n.z) < 0.999 ? normalize(cross(n, float3(0.0, 0.0, 1.0))) : normalize(cross(n, float3(1.0, 0.0, 0.0))); bt = normalize(cross(n, t)); }
      const float3 s = mapNormalTS(maps[int(m.mat.mapNormal) - 1], mx, (int(m.mat.wrapBump + 0.5) & 4) != 0, m.mat.normalStrength, muv, duv1, duv2, -1.0, m.mat.detailScale, m.mat.detailStrength);
      n = normalize(t * s.x + bt * s.y + n * s.z);
   }
#if FLD_MAT_ANY
   if (abs(m.mat.program) > 0.5 && !hairM)
   {
      // The program's tangent-space normal through the cotangent frame of the mesh uv, then its height as a bump
      // (surface gradient: n' = |det| n - sign(det) (dh/dx r1 + dh/dy r2)).
      const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
      float3 t = dp2perp * fldDuv1.x + dp1perp * fldDuv2.x, bt = dp2perp * fldDuv1.y + dp1perp * fldDuv2.y;
      if (max(dot(t, t), dot(bt, bt)) > 1e-12) { t = normalize(t); bt = normalize(bt); }
      else { t = abs(n.z) < 0.999 ? normalize(cross(n, float3(0.0, 0.0, 1.0))) : normalize(cross(n, float3(1.0, 0.0, 0.0))); bt = normalize(cross(n, t)); }
      n = normalize(t * fldNrm.x + bt * fldNrm.y + n * fldNrm.z);
      const float3 r1 = cross(dp2, n), r2 = cross(n, dp1);
      const float det = dot(dp1, r1);
      const float3 nb = abs(det) * n - sign(det) * (fldDh.x * r1 + fldDh.y * r2);
      if (dot(nb, nb) > 1e-30) n = normalize(nb);
   }
#endif
   const float nDotV = max(dot(n, viewDir), 1e-4);
   float3 shN = n; // row 5.1: the sheen lobe leans along the mesh-uv tangent (screen-derivative frame, as the normal map's)
   if (kSheen && m.mat.sheenDir != 0.0) shN = sheenTilt(n, cross(dp2, n) * shDu1.x + cross(n, dp1) * shDu2.x, m.mat.sheenDir);
   const float shNV = max(dot(shN, viewDir), 1e-4);
   const float shEv = shMax > 0.0 ? sheenE(shNV, m.mat.sheenRoughness) : 0.0;
   const float shV = 1.0 - shMax * shEv;          // the base layer's share under the sheen
   const float3 shAmb = float3(m.mat.sheenColor) * (shW * shEv); // the sheen's own share of ambient light
   const float3 f0 = mix(float3(clamp((0.04 + m.mat.f0Extra) * specMap, 0.0, 1.0)) * float3(m.mat.specTint), base, metal); // dielectric F0 from ior, specular, mapSpecular and specTint
   const float3 iridK = kLayers ? iridGain(m.mat.iridescence, m.mat.iridIor, m.mat.iridThickness, nDotV, f0) : float3(1.0);
   float3 anT = abs(n.z) < 0.999 ? normalize(cross(n, float3(0.0, 0.0, 1.0))) : normalize(cross(n, float3(1.0, 0.0, 0.0)));
   if (dot(dp1, dp1) > 1e-12 && abs(m.mat.anisotropy) > 0.001)
   {
      const float3 dp2p = cross(dp2, n), dp1p = cross(n, dp1);
      const float3 rawT = dp2p * shDu1.x + dp1p * shDu2.x;
      if (dot(rawT, rawT) > 1e-12) anT = normalize(rawT);
   }
   float3 anB = normalize(cross(n, anT));
   if (abs(m.mat.anisotropy) > 0.001) anisoRotate(n, anT, anB, m.mat.anisoRot);
   float anAx = 0.0, anAy = 0.0;
   if (abs(m.mat.anisotropy) > 0.001) anisoAlphas(rough, m.mat.anisotropy, anAx, anAy);
   // Clearcoat (GL's + IOR & tint): a layer on top; what it reflects at this angle never reaches the base below.
   const float ccR = clamp(m.mat.coatRoughness, 0.02, 1.0);
   const float ccF0 = coatF0(m.mat.coatIor > 0.5 ? m.mat.coatIor : 1.5);
   const float ccFv = ccF0 + (1.0 - ccF0) * pow(1.0 - nDotV, 5.0);
   const float3 ccAt = mix(float3(1.0), float3(m.mat.coatTint), ccW) * (1.0 - ccW * ccFv);
   float3 coatCol = float3(0.0);
   float3 col = float3(0.0);
   float3 floorBounce = float3(0.0);
   // Subsurface (C9), as GL: per channel the light bleeds past the terminator by scatter radius against curvature,
   // w = K r kappa, diffuse (N.L + w) / (1 + w)^2; translucency passes a share of the diffuse to the far side.
   const float sssW = (hairM || !kLayers) ? 0.0 : clamp(m.mat.subsurface, 0.0, 1.0), tlW = (hairM || !kLayers) ? 0.0 : clamp(m.mat.translucency, 0.0, 1.0);
   float3 ssW = float3(0.0);
   if (sssW > 0.0)
   {
      const float kap = sqrt((dot(dnx, dnx) + dot(dny, dny)) / max(dot(dp1, dp1) + dot(dp2, dp2), 1e-12));
      ssW = clamp(SSS_K * float3(m.mat.sssRadius) * kap, 0.0, 1.0);
   }
   const float frontD = (1.0 - sssW) * (1.0 - tlW);
   const int count = int(f.params.w);
   // Row 5.6: past 8 lights, this pixel's froxel lists the lights that reach it (LightClusters.h); else the first 8.
   const bool clu = f.fld.y > 8.5;
   uint cBase = 0u; int iters = count;
   if (clu)
   {
      const float4 cp = f.viewProj * float4(in.wp, 1.0);
      const uint gx = CL[0], gy = CL[1], gz = CL[2];
      const uint cx = uint(clamp((cp.x / cp.w * 0.5 + 0.5) * float(gx), 0.0, float(gx - 1)));
      const uint cy = uint(clamp((cp.y / cp.w * 0.5 + 0.5) * float(gy), 0.0, float(gy - 1)));
      const float zk = log(max(cp.w, as_type<float>(CL[4])) / as_type<float>(CL[4])) / as_type<float>(CL[5]);
      const uint cz = uint(clamp(floor(zk * float(gz)), 0.0, float(gz - 1)));
      const uint cell = CL[12u + (cz * gy + cy) * gx + cx];
      iters = int(cell & 255u); cBase = 12u + CL[3] + (cell >> 8);
   }
   for (int k = 0; k < 64; k++)
   {
      if (k >= iters) break;
      const int i = clu ? int(CL[cBase + uint(k)]) : k;
      constant LightU& L = clu ? LL[i] : f.lights[i];
      const int type = int(L.vec.w);
      if (unlitBy(m.mat.unlit, i)) continue;
      const float3 radiance0 = L.color.xyz; // linear * intensity
      if (type == 3) { col += base * (1.0 - metal) * radiance0 * L.terms.x; continue; }
      // Area lights: a small visibility loop over 8 stratified points on the rectangle (rotated per pixel and
      // frame) gives E = mean(falloff * cos at light * cos at surface * visible); the BRDF is evaluated once
      // toward the centre. Diffuse energy, shape and soft RT shadows match the tracer; kept compact for occupancy.
      float areaE = -1.0;
      if (type == 5)
      {
         float3 aR = cross(float3(0.0, 1.0, 0.0), L.aim.xyz);
         aR = dot(aR, aR) < 1e-4 ? float3(1.0, 0.0, 0.0) : normalize(aR);
         const float3 aU = cross(L.aim.xyz, aR);
         uint ars = pcg(uint(in.pos.x) * 7919u + 104729u * uint(in.pos.y)) ^ pcg(uint(f.gi.z) * 31337u + uint(i));
         const bool rtSh = kRay && (int(f.shQ.z + 0.5) & 1) != 0;
         areaE = 0.0;
         for (int si = 0; si < 8; si++)
         {
            const float jx = (float(si & 3) + rnd(ars)) * 0.25, jy = (float(si >> 2) + rnd(ars)) * 0.5;
            const float3 ao = areaOffset(L.spot.x, jx, jy);
            const float3 tl = L.vec.xyz + aR * (ao.x * L.spot.z) + aU * (ao.y * L.spot.w) - in.wp;
            const float dist = length(tl); const float3 ld = tl / max(dist, 1e-4);
            const float cl = dot(-ld, L.aim.xyz);
            float e = lightFalloff(dist, L.terms.z) * max(cl, 0.0) * areaSpreadK(L.spot.y, cl) * (hairM ? 1.0 : max(dot(n, ld), 0.0));
            if (L.terms.w > 0.0 && dist > L.terms.w) e = 0.0;
            if (e > 0.0 && rtSh && L.color.w < 0.5 && shadowT(rtArgs.tlas, instInfo, false, in.wp + (dot(n, ld) < 0.0 ? -n : n) * f.shQ.w, ld, max(dist - 0.01, 0.0), shLink(L, i)) < 0.5) e *= 1.0 - f.shP.w;
            areaE += e * 0.125;
         }
         if (areaE <= 0.0) continue;
      }
      float3 lightDir; float atten = 1.0;
      if (type == 1 || type == 4 || type == 5)
      {
         const float3 toLight = L.vec.xyz - in.wp;
         const float dist = length(toLight);
         lightDir = toLight / max(dist, 1e-4);
         atten = lightFalloff(dist, L.terms.z);
         if (L.terms.w > 0.0 && dist > L.terms.w) atten = 0.0;
         if (type == 4)
         {
            const float cosCur = spotCos(-lightDir, L.aim.xyz, L.spot.x);
            const float cosOuter = cos(abs(L.spot.x) * 0.017453292);
            const float smoothW = (1.0 - cosOuter) * L.spot.y;
            float sa = cosCur > cosOuter ? cosCur : 0.0;
            if (smoothW > 0.0) sa *= smoothstep(0.0, smoothW, cosCur - cosOuter);
            atten *= sa;
         }
         if (type != 5) atten *= iesK(LL, int(f.fld.y + 0.5), L.spot.w, L.aim.xyz, -lightDir);
         if (atten <= 0.0 && type != 5) continue; // out of reach (cutoff, cone): every term below is scaled by it
      }
      else lightDir = normalize(L.vec.xyz);
      const float3 halfway = normalize(lightDir + viewDir);
      float nDotL;
      nDotL = max(dot(n, lightDir), 0.0); // no GL sun wrap: the tracer and Cycles have none, so live and settled agree
      if (type == 5) nDotL = max(nDotL, 1e-3); // the centre may face away while part of the rectangle is seen
      if (hairM) nDotL = 1.0; // a fibre takes light from every side; the BSDF holds the cosine
      const float nlS = dot(n, lightDir);
      if (nDotL <= 0.0 && !((sssW > 0.0 && any(nlS + ssW > 0.0)) || (tlW > 0.0 && type != 5))) continue;
      const float3 nS = dot(n, lightDir) < 0.0 ? -n : n; // shadow rays leave on the light's side
      const float nDotH = max(dot(n, halfway), 0.0);
      const float3 fr = fresnel(max(dot(halfway, viewDir), 0.0), f0);
      float3 spec;
      if (abs(m.mat.anisotropy) > 0.001)
         spec = ptDAniso(nDotH, dot(anT, halfway), dot(anB, halfway), anAx, anAy) *
                ptVisAniso(nDotV, dot(anT, viewDir), dot(anB, viewDir), nDotL, dot(anT, lightDir), dot(anB, lightDir), anAx, anAy) * fr;
      else
         spec = (distGGX(nDotH, rough) * R3D_G2(nDotV, nDotL, rough) * fr) / max(4.0 * nDotV * nDotL, 1e-7);
      spec *= ggxMs(f0, rough, nDotV) * iridK;
      const float3 kD = (float3(1.0) - fr) * (1.0 - metal);
      const float3 radiance = radiance0 * atten;
      floorBounce += radiance * max(lightDir.y, 0.0) * L.terms.x;
      float shadow = 1.0;
      if (type == 5) shadow = areaE / max(atten * nDotL, 1e-6); // radiance * nDotL * shadow == radiance0 * E
      else
      {
         if (f.shP.x > 0.5 && i == int(f.shP.y)) shadow = shadowFactor(f, sm, in.wp, nS, lightDir);
         if (kRay && (int(f.shQ.z + 0.5) & 1) != 0 && L.color.w < 0.5)
         {
            float vis = -1.0;
            if ((int(f.shQ.z + 0.5) & 4) != 0 && L.aim.w > -0.5 && !strandPx) // a strand traces its own (row 5.2)
               vis = upVis(visT, visD, in.pos.xy, distance(in.wp, f.eye.xyz), int(L.aim.w + 0.5));
            if (vis < 0.0)
            {
               if (type == 1 || type == 4)
                  vis = shadowT(rtArgs.tlas, instInfo, strandPx, in.wp + nS * f.shQ.w, lightDir, max(length(L.vec.xyz - in.wp) - 0.01, 0.0), shLink(L, i));
               else
                  vis = strandPx ? sunVisStrand(rtArgs.tlas, instInfo, in.wp + nS * f.shQ.w, lightDir, (type == 0 || type == 2) ? L.spot.x : 0.0, in.pos.xy, f.gi.z, shLink(L, i))
                                 : sunVis(rtArgs.tlas, instInfo, false, in.wp + nS * f.shQ.w, lightDir, (type == 0 || type == 2) ? L.spot.x : 0.0, in.pos.xy, shLink(L, i));
            }
            shadow = mix(1.0 - f.shP.w, 1.0, vis);
         }
      }
      if (pomScale > 0.0)
         shadow *= pomShadow(maps[int(m.mat.mapNormal) - 1], mx, mb.xy, pomHt, mbx.xy, mby.xy,
                             float3(dot(lightDir, pomT), dot(lightDir, pomB), dot(lightDir, normalize(in.n))), pomScale);
      if (hairM)
      {
         col += hairAvg(viewDir, lightDir, hT, float3(m.mat.hairSigma), clamp(roughIn, 0.02, 1.0), -m.mat.hairRadialNeg, m.mat.hairShift, m.mat.ior) * radiance * shadow * L.terms.x;
         continue;
      }
      float3 shS = float3(0.0);
      float shK = 1.0;
      if (shW > 0.0) // sheen: Cycles' microfiber lobe, over a base scaled by its albedo
      {
         const float shL = m.mat.sheenDir != 0.0 ? max(dot(shN, lightDir), 0.0) : nDotL;
         shS = float3(m.mat.sheenColor) * sheenLtc(shL, shNV, dot(lightDir, viewDir), m.mat.sheenRoughness) * shW * (m.mat.sheenDir != 0.0 ? shL / max(nDotL, 1e-4) : 1.0);
         shK = shV; // Cycles scales the base by the sheen albedo at the view angle only
      }
      // Diffuse: the Lambert share, the subsurface wrap (unshadowed past the terminator, where a shadow ray from the
      // surface meets the object itself) and the back side's share (its shadow ray leaves from behind).
      float3 dif = float3(frontD * nDotL * shadow);
      if (sssW > 0.0) dif += (1.0 - tlW) * sssW * max(nlS + ssW, 0.0) / ((1.0 + ssW) * (1.0 + ssW)) * (nlS > 0.0 ? shadow : 1.0);
      if (tlW > 0.0) dif += tlW * max(-nlS, 0.0) * shadow;
      col += ((kD * base * orenNayar(n, viewDir, lightDir, nDotV, nDotL, m.mat.diffuseRough) * dif * L.terms.x + spec * nDotL * shadow * L.terms.y) * shK + shS * nDotL * shadow * L.terms.y) * radiance;
      if (ccW > 0.0) coatCol += ccW * coatSpec(nDotH, nDotV, nDotL, max(dot(halfway, viewDir), 0.0), ccR, ccF0) * L.terms.y * radiance * nDotL * shadow;
   }
   if (!(f.gi.x > 0.5)) col += base / 3.14159265 * floorBounce * (0.25 * (1.0 - n.y)) * (1.0 - metal); // fake bounce only without real GI
   // GI and traced reflections run in tr_fs at half res; this pass writes their demodulated weights instead.
   // Row 5.6: the fog's light on this surface (vis_fs, half res, its 3x3 box against noise) and how much of the
   // sky still gets through the fog to it (a), which dims the environment's own light here: fog replaces sky.
   float fogB = 0.0; // the share of this surface's hemisphere that is geometry (vis_fs)
   const float4 fogE = visE.get_width() > 1 ? fogTap(visE, visD, in.pos.xy, distance(in.wp, f.eye.xyz), fogB) : float4(0.0, 0.0, 0.0, 1.0);
   const float3 irradiance = sampleEnv(f, et, n, 1.0) * f.ambient.xyz * 3.0 * fogE.a;
   const float3 fAmb = fresnelRough(nDotV, f0, rough) * iridK;
   const float3 envRefl = sampleEnv(f, et, reflect(-viewDir, n), rough) * fAmb * (aoV * ccAt * shV) * fogE.a;
   const bool reflOn = (int(f.shQ.z + 0.5) & 2) != 0 && rough < 0.55;
   const float envKeep = reflOn ? smoothstep(0.3, 0.55, rough) : 1.0; // the env share of the reflection; the rest is traced
   const bool giOn = f.gi.x > 0.5;
   if (!giOn) col += ((float3(1.0) - fAmb) * (1.0 - metal) * base * shV + shAmb) * irradiance * aoV;
   col += base * pow(1.0 - nDotV, 3.0) * f.eye.w;
   // Glass (transmission): refract in, find the far side of the hit object, refract out (or reflect on total internal
   // reflection), shade what lies beyond. Tint and Fresnel as Render 3D's: beyond * mix(1, base, 0.4) * (1 - F).
   // Needs the TLAS; without it the glass shows the environment along one refracted ray.
   const float trans = clamp(m.mat.transmission * transMap, 0.0, 1.0);
   const bool rtOn = kRay && ((int(f.shQ.z + 0.5) & 3) != 0 || f.gi.x > 0.5);
   if (trans > 0.0 && rtOn)
   {
      const float eta = 1.0 / max(m.mat.ior, 1.0001);
      float3 rd = refract(-viewDir, n, eta);
      if (dot(rd, rd) < 1e-6) rd = reflect(-viewDir, n);
      float3 o2 = in.wp - n * f.shQ.w, d2 = rd;
      intersector<triangle_data, instancing> gt;
      gt.assume_geometry_type(geometry_type::triangle); gt.force_opacity(forced_opacity::opaque);
      ray gr(o2, d2, 0.0, 1e4);
      intersection_result<triangle_data, instancing> gh = gt.intersect(gr, rtArgs.tlas);
      if (gh.type == intersection_type::triangle)
      {
         constant RInst& I = instInfo[recOf(instInfo, gh)];
         const device uint* ib = reinterpret_cast<const device uint*>(I.ib);
         const device float* vb = reinterpret_cast<const device float*>(I.vb);
         const uint3 ix = uint3(ib[gh.primitive_id * 3], ib[gh.primitive_id * 3 + 1], ib[gh.primitive_id * 3 + 2]);
         const float2 bc = gh.triangle_barycentric_coord;
         const float3 w3 = float3(1.0 - bc.x - bc.y, bc.x, bc.y);
         const float3 nl = float3(vb[ix.x * 6 + 3], vb[ix.x * 6 + 4], vb[ix.x * 6 + 5]) * w3.x
                         + float3(vb[ix.y * 6 + 3], vb[ix.y * 6 + 4], vb[ix.y * 6 + 5]) * w3.y
                         + float3(vb[ix.z * 6 + 3], vb[ix.z * 6 + 4], vb[ix.z * 6 + 5]) * w3.z;
         float3 ne = normalize((I.normalM * float4(nl, 0.0)).xyz);
         if (dot(ne, d2) < 0.0) ne = -ne; // outward, along the ray leaving the object
         const float3 pe = o2 + d2 * gh.distance;
         float3 od = refract(d2, -ne, 1.0 / eta);
         if (dot(od, od) < 1e-6) od = reflect(d2, -ne);
         o2 = pe + ne * f.shQ.w; d2 = od;
      }
      float3 hp, hn, alb, mir;
      const float3 beyond = shadeHit(f, et, rtArgs.tlas, instInfo, maps, o2, d2, 0.0, false, hp, hn, alb, mir, true, -1, true);
      col = mix(col, beyond * mix(float3(1.0), base, 0.4) * (float3(1.0) - fAmb), trans);
   }
   else if (trans > 0.0)
   {
      // No rays this frame: see the environment through the glass along the refracted view, tinted the same way.
      float3 rd = refract(-viewDir, n, 1.0 / max(m.mat.ior, 1.0001));
      if (dot(rd, rd) < 1e-6) rd = reflect(-viewDir, n);
      col = mix(col, sampleEnv(f, et, rd, 0.0) * mix(float3(1.0), base, 0.4) * (float3(1.0) - fAmb), trans);
   }
   col += (float3(1.0) - fresnelRough(nDotV, f0, rough) * iridK) * (1.0 - metal) * base * fogE.rgb * aoV; // as diffuse ambient
   col = col * ccAt + coatCol + (ccW > 0.0 ? sampleEnv(f, et, reflect(-viewDir, n), ccR) * (ccW * ccFv) : float3(0.0));
   col += float3(m.mat.emission) * emMap;
#if FLD_MAT_ANY
   col += fldEmD;
#endif
   const float opaque = (trans > 0.0 && rtOn) ? 1.0 - trans : 1.0; // glass takes no GI of its own
   // Row 5.4: the fog between the eye and this surface (vis_fs, half res), a 3x3 box of texels against its noise.
   float3 fogIn = float3(0.0); float fogT = 1.0;
   if (visF.get_width() > 1)
   {
      float bs = 0.0;
      const float4 a = fogTap(visF, visD, in.pos.xy, distance(in.wp, f.eye.xyz), bs);
      fogIn = a.rgb; fogT = a.a;
   }
   FOut o;
   if (!kMrt)
   {
      float3 fin = ((col + envRefl) * fogT + fogIn) * f.params.x;
      fin = toneMap(fin, int(f.params.y));
      o.c0 = float4(toSrgb(fin), 1.0);
      return o;
   }
   // With GI, the rough share of the reflection sees the room, not only the env: its lobe is wide enough that the
   // cosine-weighted GI radiance stands in for it (both carry the env on a miss, ambient * 3 == 1 in linear terms).
   o.c0 = float4(((col + (giOn ? float3(0.0) : envRefl * envKeep)) * fogT + fogIn) * f.params.x, 1.0);
   o.c1 = float4(giOn ? (((float3(1.0) - fAmb) * (1.0 - metal) * base * opaque + fAmb * envKeep) * shV + shAmb * opaque) * f.gi.y * f.params.x * (aoV * ccAt) : float3(0.0), rough); // GI weight
   o.c2 = float4(fAmb * (1.0 - envKeep) * f.params.x * (aoV * ccAt * shV), reflOn ? 1.0 : 0.0); // traced-reflection weight
   o.c1.rgb *= fogT * fogE.a; o.c2.rgb *= fogT * fogE.a; // the traced GI and reflections see the env through the fog too
   // The fog along the view scatters the room's bounce light too (vis_fs scatters only the lights and the sky): the
   // GI at this surface stands in for the field the view ray crosses, an even isotropic field (the phase integrates to
   // 1, so in-scatter = albedo x (1 - T)), through the fog it crossed (fogE.a), and only its share from geometry
   // (fogB): the sky's share is already in vis_fs, and open haze would count it twice.
   if (giOn && visF.get_width() > 1) o.c1.rgb += f.ambient.w * (1.0 - fogT) * fogE.a * fogB * f.gi.y * f.params.x;
   o.c3 = float4(n, length(in.wp - f.eye.xyz));
   o.c4 = in.iid;
   return o;
}

// ---- Half-res trace (R3): each half-res texel traces at one full-res pixel 2q + off, off rotating over the 2x2
// each frame; every lane traces (no idle quad lanes). Position from the eye ray and the guide distance.
struct TrU { float4x4 invVP; float4 info; float4 hist; PrevU pv; }; // info: offset x, y, full width, height; hist.x: GI history valid
struct TrOut { float4 g [[color(0)]]; float4 r [[color(1)]]; }; // raw GI irradiance / reflection radiance, a = valid
fragment TrOut tr_fs(SkyOut in [[stage_in]], constant TrU& u [[buffer(0)]], constant FrameU& f [[buffer(1)]],
                     constant RTArgs& rtArgs [[buffer(3)]], constant RInst* instInfo [[buffer(4)]],
                     device atomic_uint* wl [[buffer(2)]], // hist.y: 1 = the world's light memory is on
                     texture2d<float> nz [[texture(0)]], texture2d<float> gw [[texture(1)]], texture2d<float> rw [[texture(2)]],
                     texture2d<float> hist [[texture(3)]], texture2d<float> pnz [[texture(4)]], texture2d<float> et [[texture(9)]],
                     array<texture2d<float>, 64> maps [[texture(10)]])
{
   const bool hv = u.hist.x > 0.5, wlOn = u.hist.y > 0.5;
   TrOut o; o.g = float4(0.0); o.r = float4(0.0);
   const uint2 px = uint2(in.pos.xy) * 2u + uint2(u.info.xy);
   if (px.x >= uint(u.info.z) || px.y >= uint(u.info.w)) return o;
   const float4 c = nz.read(px);
   if (c.w <= 0.0) return o;
   const float3 n = normalize(c.xyz);
   const float2 ndc = float2(2.0 * (float(px.x) + 0.5) / u.info.z - 1.0, 2.0 * (float(px.y) + 0.5) / u.info.w - 1.0);
   const float4 pw = u.invVP * float4(ndc, 1.0, 1.0);
   const float3 d = normalize(pw.xyz / pw.w - f.eye.xyz);
   const float3 org = f.eye.xyz + d * c.w + n * f.shQ.w;
   const float4 g = gw.read(px);
   const float rough = g.w;
   if (any(g.rgb > 0.0))
   {
      uint seed = pcg(px.x + 8192u * px.y) ^ pcg(uint(f.gi.z) * 9781u + 1u);
      const int rays = max(int(f.gi.w), 1);
      float3 acc = float3(0.0);
      for (int k = 0; k < rays; k++)
      {
         const float3 dir = cosineDir(n, rnd(seed), rnd(seed));
         float3 hp, hn, alb, mir;
         float3 L1 = shadeHit(f, et, rtArgs.tlas, instInfo, maps, org, dir, 1.0, true, hp, hn, alb, mir, false, int(rnd(seed) * f.params.w), false);
         float3 irr;
         if (any(alb > 0.0) && hv && histAt(u.pv, pnz, hist, hp, hn, irr))
            L1 += alb * irr; // every bounce through last frame's GI at that point
         else if (any(mir > 0.0))
         {
            // Metal hit: follow its mirror direction every frame (an env-only answer leaves what a mirror lights dark).
            float3 hp2, hn2, alb2, mir2;
            const float3 L2 = shadeHit(f, et, rtArgs.tlas, instInfo, maps, hp + hn * f.shQ.w, reflect(dir, hn), 0.3, false, hp2, hn2, alb2, mir2, true, int(rnd(seed) * f.params.w), true, float2(rnd(seed), rnd(seed)));
            float3 irr2;
            L1 += mir * (hv && any(alb2 > 0.0) && histAt(u.pv, pnz, hist, hp2, hn2, irr2) ? L2 + alb2 * irr2
                                                                                  : L2 / (1.0 - clamp(dot(alb2, float3(0.3333)), 0.0, 0.8)));
         }
         else if (any(alb > 0.0) && wlOn)
         {
            const bool known = wlRead(wl, f.eye.xyz, hp, hn, org, float3(rnd(seed), rnd(seed), rnd(seed)) - 0.5, irr);
            if (known) L1 += alb * irr;
            if (!known || rnd(seed) < 0.125)
            {
               float3 hp2, hn2, alb2, mir2, irr2;
               const float3 o2 = hp + hn * f.shQ.w;
               float3 L2 = shadeHit(f, et, rtArgs.tlas, instInfo, maps, o2, cosineDir(hn, rnd(seed), rnd(seed)), 1.0, true, hp2, hn2, alb2, mir2, true, int(rnd(seed) * f.params.w), true, float2(rnd(seed), rnd(seed)));
               if (any(alb2 > 0.0))
               {
                  if ((hv && histAt(u.pv, pnz, hist, hp2, hn2, irr2)) || (u.hist.z < 0.5 && wlRead(wl, f.eye.xyz, hp2, hn2, o2, float3(rnd(seed), rnd(seed), rnd(seed)) - 0.5, irr2))) L2 += alb2 * irr2; // not while a light changes: cells would hand the old light round
                  else L2 /= 1.0 - clamp(dot(alb2, float3(0.3333)), 0.0, 0.8); // nothing known there yet: the geometric tail
               }
               wlAdd(wl, f.eye.xyz, hp, hn, L2);
               if (!known) L1 += alb * L2;
            }
         }
         else if (any(alb > 0.0) && ((uint(f.gi.z) >> 2) & 1u) == 0u)
         {
            // Second bounce every other 4-frame cycle at twice the weight (unbiased; the history blends it);
            // later bounces as the geometric tail of that hit's albedo.
            float3 hp2, hn2, alb2, mir2;
            const float3 d2 = cosineDir(hn, rnd(seed), rnd(seed));
            const float3 L2 = shadeHit(f, et, rtArgs.tlas, instInfo, maps, hp + hn * f.shQ.w, d2, 1.0, true, hp2, hn2, alb2, mir2, true, int(rnd(seed) * f.params.w), true, float2(rnd(seed), rnd(seed)));
            const float a = clamp(dot(alb2, float3(0.3333)), 0.0, 0.8);
            L1 += alb * L2 * 2.0 / (1.0 - a);
         }
         acc += L1;
      }
      o.g = float4(acc / float(rays), 1.0);
      if (wlOn) wlAdd(wl, f.eye.xyz, org - n * f.shQ.w, n, o.g.rgb); // what the eye sees is known when it turns away
   }
   if (rw.read(px).w > 0.5)
   {
      uint rs = pcg(px.x * 1973u + 9277u * px.y) ^ pcg(uint(f.gi.z) * 26699u + 7u);
      float3 jd = reflect(d, n);
      if (rough > 0.04)
      {
         jd = reflect(d, ggxSampleH(n, rough * rough, rnd(rs), rnd(rs))); // the GGX lobe the tracer samples
         if (dot(jd, n) < 0.02) jd = normalize(jd + n * (0.02 - dot(jd, n)));
      }
      o.r = float4(traceReflection(u.pv, f, et, rtArgs.tlas, instInfo, maps, org, jd, rough, rs, pnz, hist, hv, reflect(d, n), wl, wlOn), 1.0);
   }
   return o;
}

// Light that follows (3d-goals B1, B2). fl: x 1 = on, y the camera moved, z an object moved, w the scene's light changed
// in the last half second. The history's alpha holds how many frames it has gathered; 64 = settled.
struct FlU { float4x4 invVP; PrevU pv; float4 eye; float4 fl; };
constant float kHistFull = 64.0;
// Where this pixel's surface was in the last frame's picture; its history there, checked tap by tap against that
// frame's guide. False: nothing usable (just uncovered, or from outside the picture).
bool histFollow(constant FlU& m, const device float4x4* toPrev, uint id, uint2 px, float4 cz, texture2d<float> pnz,
                texture2d<float> hist, texture2d<float> rhist, thread float4& h, thread float4& rh, thread int2& shift)
{
   const float2 sz = float2(pnz.get_width(), pnz.get_height());
   const float2 ndc = 2.0 * (float2(px) + 0.5) / sz - 1.0;
   const float4 pw = m.invVP * float4(ndc, 1.0, 1.0);
   const float3 d = normalize(pw.xyz / pw.w - m.eye.xyz);
   float3 p = m.eye.xyz + d * cz.w, n = normalize(cz.xyz);
   bool still = m.fl.y < 0.5;
   if (id > 0u && m.fl.z > 0.5)
   {
      const float4x4 t = toPrev[id - 1u];
      const float3 q = (t * float4(p, 1.0)).xyz;
      if (any(abs(q - p) > 1e-6 * (1.0 + abs(p)))) { still = false; p = q; n = normalize((t * float4(n, 0.0)).xyz); }
   }
   const float3 v = p - m.pv.eye.xyz;
   const float dist = length(v);
   // The guide's distance changes fast across a surface seen edge-on: allow for the slope.
   const float tol = 0.01 * dist / clamp(abs(dot(n, v)) / max(dist, 1e-6), 0.1, 1.0) + 1e-3;
   if (still)
   {
      const float4 g = pnz.read(px);
      if (g.w <= 0.0 || abs(g.w - dist) > tol || dot(g.xyz, n) < 0.9) return false;
      h = hist.read(px); rh = rhist.read(px); return true;
   }
   const float4 c = m.pv.vp * float4(p, 1.0);
   if (c.w <= 1e-4) return false;
   const float2 at = (c.xy / c.w * 0.5 + 0.5) * sz - 0.5, f0 = floor(at), fr = at - f0;
   shift = int2(floor(at + 0.5)) - int2(px);
   float4 hs = float4(0.0), rs = float4(0.0); float ws = 0.0;
   for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++)
   {
      const int2 q = int2(f0) + int2(x, y);
      if (q.x < 0 || q.y < 0 || q.x >= int(sz.x) || q.y >= int(sz.y)) continue;
      const float4 g = pnz.read(uint2(q));
      if (g.w <= 0.0 || abs(g.w - dist) > tol || dot(g.xyz, n) < 0.9) continue;
      const float w = (x == 0 ? 1.0 - fr.x : fr.x) * (y == 0 ? 1.0 - fr.y : fr.y);
      hs += hist.read(uint2(q)) * w; rs += rhist.read(uint2(q)) * w; ws += w;
   }
   if (ws < 0.02) return false;
   h = hs / ws; rh = rs / ws; return true;
}
// How sure we are that the light around this pixel is no longer what the history says: the mean of this frame's traces
// over a patch of the same surface against the mean of the history at the very same points, in standard errors of
// that difference. No old ray is traced again. 0 = noise explains it, 1 = the light changed.
float lightChanged(int2 px, int2 off, float4 cz, texture2d<float> nz, texture2d<float> tr, texture2d<float> hist, int2 shift)
{
   const int W = int(nz.get_width()), H = int(nz.get_height()), HW = int(tr.get_width()), HH = int(tr.get_height());
   const int2 q0 = (px - off + 1) / 2;
   const float3 lum = float3(0.2126, 0.7152, 0.0722);
   float sn = 0.0, so = 0.0, sq = 0.0, k = 0.0;
   for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++)
   {
      const int2 q = q0 + int2(x, y) * 2, s = q * 2 + off;
      if (q.x < 0 || q.y < 0 || q.x >= HW || q.y >= HH || s.x >= W || s.y >= H) continue;
      const float4 cs = nz.read(uint2(s));
      if (cs.w <= 0.0 || dot(cs.xyz, cz.xyz) < 0.9 || abs(cs.w - cz.w) > 0.05 * cz.w) continue;
      const float4 t = tr.read(uint2(q));
      const int2 hq = s + shift;
      if (t.a < 0.5 || hq.x < 0 || hq.y < 0 || hq.x >= W || hq.y >= H) continue;
      const float a = dot(t.rgb, lum), b = dot(hist.read(uint2(hq)).rgb, lum), e = a - b;
      sn += a; so += b; sq += e * e; k += 1.0;
   }
   if (k < 6.0) return 0.0;
   const float a = sn / k, b = so / k, e = abs(a - b), big = max(max(a, b), 1e-5);
   const float se = sqrt(max(sq / k - (a - b) * (a - b), 0.0) / (k - 1.0)) + 0.01 * big;
   return smoothstep(2.0, 4.0, e / se) * smoothstep(0.04, 0.2, e / big);
}
struct ResU { float4 p; float4 clear; float4 q; }; // p: blend alpha, tonemap, history valid, refl blend; q: half-res offset x, y, GI on, HDRI background
struct ResOut { float4 c0 [[color(0)]]; float4 c1 [[color(1)]]; float4 c2 [[color(2)]]; };
// Joint-bilateral upsample of the half-res trace (3x3 texels, spatial x normal x distance weights, a small floor so
// thin features fall back to their spatial neighbours), temporal accumulation, then remodulation by the weights.
fragment ResOut res_fs(SkyOut in [[stage_in]], constant ResU& u [[buffer(0)]], texture2d<float> hdr [[texture(0)]], texture2d<float> gw [[texture(1)]],
                       texture2d<float> hist [[texture(2)]], texture2d<float> rw [[texture(3)]], texture2d<float> rhist [[texture(4)]],
                       texture2d<float> trG [[texture(5)]], texture2d<float> trR [[texture(6)]], texture2d<float> nz [[texture(7)]],
                       constant FlU& mv [[buffer(1)]], const device float4x4* toPrev [[buffer(2)]],
                       texture2d<float> pnz [[texture(8)]], texture2d<uint> ids [[texture(9)]])
{
   const uint2 px = uint2(in.pos.xy);
   const float4 c = hdr.read(px);
   ResOut o;
   if (c.a < 0.5)
   {
      float3 b = c.rgb; b = toneMap(b, int(u.p.y));
      o.c0 = u.q.w > 0.5 ? float4(toSrgb(b), 1.0) : float4(u.clear.xyz, 1.0); o.c1 = float4(0.0); o.c2 = float4(0.0); return o;
   }
   const float4 cz = nz.read(px);
   const float4 wg = gw.read(px), wr = rw.read(px);
   const int2 off = int2(u.q.xy);
   const int2 q0 = (int2(px) - off + 2) / 2 - 1;
   const int W = int(hdr.get_width()), H = int(hdr.get_height()), HW = int(trG.get_width()), HH = int(trG.get_height());
   float3 g = float3(0.0), r = float3(0.0); float gs = 0.0, rsum = 0.0;
   for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
   {
      const int2 q = q0 + int2(x, y);
      if (q.x < 0 || q.y < 0 || q.x >= HW || q.y >= HH) continue;
      const int2 s = q * 2 + off;
      if (s.x >= W || s.y >= H) continue;
      const float4 cs = nz.read(uint2(s));
      if (cs.w <= 0.0) continue;
      const float2 dd = float2(s - int2(px));
      const float wn = pow(max(dot(cz.xyz, cs.xyz), 0.0), 32.0);
      const float wz = exp(-abs(cs.w - cz.w) / (0.02 * cz.w + 1e-3));
      const float w = exp(-dot(dd, dd) * 0.35) * (wn * wz + 1e-3);
      const float4 tg = trG.read(uint2(q)); if (tg.a > 0.5) { g += tg.rgb * w; gs += w; }
      const float4 tr = trR.read(uint2(q)); if (tr.a > 0.5) { r += tr.rgb * w; rsum += w; }
   }
   const bool haveG = gs > 0.0, haveR = rsum > 0.0;
   g /= max(gs, 1e-8); r /= max(rsum, 1e-8);
   float3 h = hist.read(px).rgb;
   bool hv = u.p.z > 0.5;
   float4 rh = rhist.read(px); // a: the mean square of the bounce light's brightness, for the cleaning (B5)
   bool rv = u.clear.w > 0.5;
   float gb = u.p.x, rb = u.p.w, len = kHistFull;
   if (mv.fl.x > 0.5 && (hv || rv))
   {
      float4 hh = hist.read(px);
      bool found = true; int2 shift = int2(0);
      if (mv.fl.y > 0.5 || mv.fl.z > 0.5) found = histFollow(mv, toPrev, ids.read(px).x, px, cz, pnz, hist, rhist, hh, rh, shift);
      len = found ? clamp(hh.a, 1.0, kHistFull) : 0.0;
      h = hh.rgb; hv = hv && found; rv = rv && found;
      if (hv && mv.fl.w > 0.5 && u.q.z > 0.5) len = min(len, mix(kHistFull, 1.0, sqrt(lightChanged(int2(px), off, cz, nz, trG, hist, shift))));
      len = haveG ? min(len + 1.0, kHistFull) : max(len, 1.0);
      gb = max(u.p.x, 1.0 / len);
      // A mirror image does not travel with the surface it is seen in: polished surfaces keep the short memory while
      // anything moves; rough ones follow like the bounce light.
      const float quick = (mv.fl.y > 0.5 || mv.fl.z > 0.5 || mv.fl.w > 0.5) ? mix(0.7, 0.2, smoothstep(0.15, 0.5, wg.a)) : u.p.w;
      rb = max(quick, 1.0 / len);
   }
   const float3 acc = u.q.z < 0.5 ? float3(0.0) : (haveG ? (hv ? mix(h, g, gb) : g) : (hv ? h : float3(0.0))); // GI off -> no GI, never stale history
   const float3 racc = wr.a < 0.5 ? float3(0.0) : (haveR ? (rv ? mix(rh.rgb, r, rb) : r) : (rv ? rh.rgb : float3(0.0)));
   float3 col = c.rgb + wg.rgb * acc + wr.rgb * racc;
   col = toneMap(col, int(u.p.y));
   o.c0 = float4(toSrgb(col), 1.0);
   o.c1 = float4(acc, len);
   const float lg = dot(g, float3(0.2126, 0.7152, 0.0722));
   o.c2 = float4(racc, mv.fl.x > 0.5 ? (haveG ? (hv && rv ? mix(rh.a, lg * lg, gb) : lg * lg) : rh.a) : 1.0);
   return o;
}


// ---- GI denoiser (R3): edge-aware a-trous over the temporally accumulated GI, 5x5 B3 kernel at growing steps,
// weights stopped by normal and distance so light does not bleed across edges; then the composite.
// Light that follows (B5): p.y > 0 also stops the blur at differences larger than the noise that is left there, so
// settled light keeps its contact shadows and only what is still noisy is smoothed.
struct AtU { float4 p; }; // x step, y how many standard errors a neighbour may differ by (0: any)
fragment float4 at_fs(SkyOut in [[stage_in]], constant AtU& u [[buffer(0)]], texture2d<float> gi [[texture(0)]], texture2d<float> nz [[texture(1)]], texture2d<float> sq [[texture(2)]])
{
   const int2 px = int2(in.pos.xy);
   const float4 c = nz.read(uint2(px));
   if (c.w <= 0.0) return float4(0.0);
   const int step = int(u.p.x);
   const float k[3] = { 0.375, 0.25, 0.0625 };
   const int W = int(gi.get_width()), H = int(gi.get_height());
   const float3 lum = float3(0.2126, 0.7152, 0.0722);
   const float4 g0 = gi.read(uint2(px));
   float l0 = 0.0;
   float may = 0.0; // the largest difference noise explains; 0 = not asked, or too young to tell
   if (u.p.y > 0.0 && g0.a > 4.0)
   {
      // A place is compared by what its neighbourhood shows, not by its own value: a lone bright sample would
      // otherwise find every neighbour too different and stay as a speck.
      float var = 0.0, k9 = 0.0;
      for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
      {
         const int2 q = clamp(px + int2(x, y) * 3, int2(0), int2(W, H) - 1);
         const float4 cq = nz.read(uint2(q));
         if (cq.w <= 0.0) continue;
         const float w = pow(max(dot(c.xyz, cq.xyz), 0.0), 64.0) * exp(-abs(cq.w - c.w) / (0.04 * c.w + 1e-3)) + 1e-4;
         const float l = dot(gi.read(uint2(q)).rgb, lum);
         var += w * max(sq.read(uint2(q)).a - l * l, 0.0); l0 += w * l; k9 += w;
      }
      l0 /= k9;
      // The history has been through this blur, so its samples are no longer independent: count few of them.
      may = u.p.y * sqrt(var / k9 / min(g0.a, 12.0)) + 0.02 * l0 + 1e-5;
   }
   float3 sum = float3(0.0); float wsum = 0.0;
   for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++)
   {
      const int2 q = px + int2(x, y) * step;
      if (q.x < 0 || q.y < 0 || q.x >= W || q.y >= H) continue;
      const float4 cq = nz.read(uint2(q));
      if (cq.w <= 0.0) continue;
      const float wn = pow(max(dot(c.xyz, cq.xyz), 0.0), 64.0);
      const float wz = exp(-abs(cq.w - c.w) / max(0.01 * c.w * float(step) * length(float2(x, y)) + 1e-3, 1e-3));
      const float3 gq = gi.read(uint2(q)).rgb;
      const float w = k[abs(x)] * k[abs(y)] * wn * wz * (may > 0.0 ? exp(-abs(dot(gq, lum) - l0) / may) : 1.0);
      sum += gq * w; wsum += w;
   }
   return float4(sum / max(wsum, 1e-6), gi.read(uint2(px)).a); // a: the history's length, kept
}
// Live depth of field: Render 3D's post blur (Render3DPost.cpp) on the finished picture. The circle of confusion is
// aperture px x |d - focus| / d from the depth buffer; taps on a golden-angle spiral turned per pixel, each weighted by
// whether its own circle reaches back here, so a sharp subject does not bleed onto a blurred background.
struct DofU { float4x4 invVP; float4 info; float4 lens; float4 eye; }; // info: width, height, aperture px, max coc; lens: focus, blades, turn, ratio
float dofCoc(constant DofU& u, depth2d<float> dt, int2 p)
{
   p = clamp(p, int2(0), int2(u.info.xy) - 1);
   const float z = dt.read(uint2(p));
   float dist = 1.0e4;
   if (z < 0.999999)
   {
      const float2 ndc = float2(2.0 * (float(p.x) + 0.5) / u.info.x - 1.0, 2.0 * (float(p.y) + 0.5) / u.info.y - 1.0);
      const float4 pw = u.invVP * float4(ndc, z * 2.0 - 1.0, 1.0);
      dist = length(pw.xyz / pw.w - u.eye.xyz);
   }
   return clamp(u.info.z * abs(dist - u.lens.x) / max(dist, 1.0e-3), 0.0, u.info.w);
}
fragment float4 dof_fs(SkyOut in [[stage_in]], constant DofU& u [[buffer(0)]], texture2d<float> col [[texture(0)]], depth2d<float> dt [[texture(1)]])
{
   const int2 px = int2(in.pos.xy);
   const float4 c0 = col.read(uint2(px));
   const float coc0 = dofCoc(u, dt, px);
   if (coc0 < 0.5) return c0;
   float4 sum = c0; float wsum = 1.0;
   const int taps = int(clamp(12.0 + coc0 * 2.0, 24.0, 48.0));
   const float rot = 6.2831853 * fract(52.9829189 * fract(dot(in.pos.xy, float2(0.06711056, 0.00583715))));
   for (int i = 0; i < taps; i++)
   {
      const float a = rot + float(i) * 2.399963;
      float r = sqrt((float(i) + 0.5) / float(taps)) * coc0;
      if (u.lens.y >= 3.0)
      {
         const float seg = 6.2831853 / u.lens.y;
         r *= cos(0.5 * seg) / cos(fmod(fmod(a - u.lens.z, seg) + seg, seg) - 0.5 * seg);
      }
      float2 off = float2(cos(a), sin(a)) * r;
      off *= u.lens.w >= 1.0 ? float2(1.0 / u.lens.w, 1.0) : float2(1.0, u.lens.w);
      r = length(off);
      const int2 q = clamp(px + int2(round(off)), int2(0), int2(u.info.xy) - 1);
      const float w = clamp(dofCoc(u, dt, q) - r + 1.0, 0.0, 1.0);
      if (w <= 0.0) continue;
      sum += col.read(uint2(q)) * w; wsum += w;
   }
   return sum / wsum;
}
struct CompU { float4 p; float4 clear; }; // p.y tonemap, p.z HDRI background
fragment float4 comp_fs(SkyOut in [[stage_in]], constant CompU& u [[buffer(0)]], texture2d<float> hdr [[texture(0)]], texture2d<float> gi [[texture(1)]], texture2d<float> rfl [[texture(2)]],
                        texture2d<float> gw [[texture(3)]], texture2d<float> rw [[texture(4)]])
{
   const uint2 px = uint2(in.pos.xy);
   const float4 c = hdr.read(px);
   if (c.a < 0.5)
   {
      float3 b = c.rgb; b = toneMap(b, int(u.p.y));
      return u.p.z > 0.5 ? float4(toSrgb(b), 1.0) : float4(u.clear.xyz, 1.0);
   }
   float3 col = c.rgb + gw.read(px).rgb * gi.read(px).rgb + rw.read(px).rgb * rfl.read(px).rgb;
   col = toneMap(col, int(u.p.y));
   return float4(toSrgb(col), 1.0);
}

// ---- path tracer: progressive, one sample per pass, accumulated in RGBA32F (rgb = radiance sum, a = coverage sum)
// Settle's ray origins: Waechter and Binder's offset (Ray Tracing Gems, ch. 6). The hit point moves a few float ulps
// off the surface along n, so it is clear of its own triangle at any distance from the origin, yet thin layers (a
// 0.2 mm gap between glass and water) are never stepped over, as a fixed scene-unit offset does in wide shots.
static inline float3 offRay(float3 p, float3 n)
{
   const float kOrigin = 1.0 / 32.0, kFloat = 1.0 / 65536.0, kInt = 256.0;
   const int3 of = int3(kInt * n);
   const float3 pi = float3(as_type<float>(as_type<int>(p.x) + (p.x < 0.0 ? -of.x : of.x)),
                            as_type<float>(as_type<int>(p.y) + (p.y < 0.0 ? -of.y : of.y)),
                            as_type<float>(as_type<int>(p.z) + (p.z < 0.0 ? -of.z : of.z)));
   return float3(abs(p.x) < kOrigin ? p.x + kFloat * n.x : pi.x, abs(p.y) < kOrigin ? p.y + kFloat * n.y : pi.y,
                 abs(p.z) < kOrigin ? p.z + kFloat * n.z : pi.z);
}

struct PtU { float4x4 invVP; float4 info; float4 em; float4 lens; float4 lr; float4 lu; float4 lf; float4 fog; float4 fogC; float4 fogLo; float4 fogHi; float4 fogN; float4 rest; float4 tile; }; // rest.x: noise under which an 8x8 block sits a pass out (0: none does); info: x prior samples, y max bounces, z frame, w width; em: x emitter triangles, y chance to sample one; tile: x0, y0, fullW, fullH (0 = full)
// lens: thin-lens radius, focus distance, blades (below 3 round), blade turn; lr/lu/lf: camera right (w = bokeh ratio), up, forward
// fog (row 5.3): x extinction per unit (0 off), y HG g; fogC the scattered share; fogLo/fogHi the medium's box;
// absorption per unit r, g, b in fog.w, fogLo.w, fogHi.w; fogN: x patchiness 0..1, y patches per unit
// One emissive triangle in world space. p0.w: cumulative selection chance (by power); e1.w: selection chance / area.
struct EmTri { float4 p0; float4 e1; float4 e2; float4 em; };
// The path tracer's BSDF, ported from Render 3D's GL tracer (evalOpaqueTerms, lobeProbs) so the two agree:
// height-correlated Smith visibility, Fresnel at the half vector, diffuse takes what the specular leaves.
#ifdef R3D_AB_PTFRESNEL
float3 ptF(float c, float3 f0) { return fresnelExact(c, f0); }
#else
float3 ptF(float c, float3 f0) { return f0 + (float3(1.0) - f0) * ptS5(c); }
#endif
// Multiple-scattering gain for the tracer's own lobe (Kulla and Conty 2017, Turquin 2019): E is that lobe's
// directional albedo at F = 1, baked by quadrature into a 16x16 table (x = nV, y = roughness) at start-up.
constexpr sampler kELut(filter::linear, address::clamp_to_edge);
float3 ptMs(float3 f0, float rough, float nV, texture2d<float> eLut)
{
   const float E = clamp(eLut.sample(kELut, float2(nV, rough), level(0.0)).r, 0.05, 1.0);
   return float3(1.0) + f0 * (1.0 / E - 1.0);
}
float2 ptProbs(float3 f0, float metal, float nV)
{
   const float f0s = max(f0.x, max(f0.y, f0.z)), fV = f0s + (1.0 - f0s) * ptS5(nV);
   float spec = mix(fV, 1.0, metal);
   const float diff = (1.0 - metal) * (1.0 - fV);
   spec = max(spec, 0.05 * (spec + diff));
   return float2(spec, diff) / max(spec + diff, 1e-6);
}
// Glass: the exact unpolarised dielectric Fresnel (eta = n_i / n_t, 1 past the critical angle) and Smith G1 for GGX.
// f(V, L) * cos(L), and the pdf of drawing L by ptProbs. w: a light's diffuse and specular terms.
float3 ptEval(float3 n, float3 V, float3 L, float3 base, float metal, float rough, float3 f0, float2 w, float3 ms, thread float& pdf, float diffRough = 0.0)
{
   const float nL = dot(n, L);
   if (nL <= 1e-6) { pdf = 0.0; return float3(0.0); }
   const float nV = max(dot(n, V), 1e-4);
   const float3 H = normalize(V + L);
   const float nH = max(dot(n, H), 0.0), vH = max(dot(V, H), 1e-4);
   const float a = max(0.002, rough * rough);
   const float D = ptD(nH, a);
   const float3 F = ptF(vH, f0);
   const float3 fr = D * ptVis(nV, nL, a) * F * ms * w.y + (float3(1.0) - F) * (1.0 - metal) * base * (w.x * orenNayar(n, V, L, nV, nL, diffRough));
   const float2 p = ptProbs(f0, metal, nV);
   pdf = p.x * D * nH / max(4.0 * vH, 1e-6) + p.y * nL / 3.14159265;
   return fr * nL;
}
// What a settle ray met. Holes in an opacity map are passed inside the ray's one walk of the tree: starting over from
// the root at each hole of a leaf cost two thirds of a foliage picture.
struct PtHit { intersection_type type; float distance; uint primitive_id, geometry_id, instance_id; float2 triangle_barycentric_coord; };
inline bool cutBy(constant RInst& I) { return kCut && I.mat.mapOpacity > 0.5 && I.mat.program == 0.0; } // as CutOut() marks them for the tree
#if __METAL_VERSION__ >= 240
bool cutOpen(constant RInst& I, array<texture2d<float>, 64> maps, uint prim, float2 bc, uint salt)
{
   const device uint* ib = reinterpret_cast<const device uint*>(I.ib);
   const uint3 ix = uint3(ib[prim * 3], ib[prim * 3 + 1], ib[prim * 3 + 2]);
   const float3 w3 = float3(1.0 - bc.x - bc.y, bc.x, bc.y);
   float2 uv = float2(0.0);
   if (I.uvb != 0)
   {
      const device float* uvp = reinterpret_cast<const device float*>(I.uvb);
      uv = float2(uvp[ix.x * 2], uvp[ix.x * 2 + 1]) * w3.x + float2(uvp[ix.y * 2], uvp[ix.y * 2 + 1]) * w3.y + float2(uvp[ix.z * 2], uvp[ix.z * 2 + 1]) * w3.z;
   }
   const float cutAt = I.mat.alphaCutoff, clear = I.mat.clear;
   float alpha = 1.0 - clear;
   if (I.mat.mapSpace < 0.5 && I.mat.breakup <= 0.001 && all(float3(I.mat.mapRotate) == 0.0)) // the usual card: no turning to work out
      alpha *= mapL(maps[int(I.mat.mapOpacity) - 1], int(I.mat.wrapBump + 0.5) & 3, uv * float3(I.mat.mapScale).xy + float3(I.mat.mapTranslate).xy, 0.0).r;
   else
   {
   const MapX mx = mapX(I.mat);
   float3 lp = float3(0.0), n = float3(0.0, 0.0, 1.0);
   if (mx.space != 0) // only these mappings need the place and the facing
   {
      const device float* vb = reinterpret_cast<const device float*>(I.vb);
      const device packed_float3* v0 = reinterpret_cast<const device packed_float3*>(vb + ix.x * 6);
      const device packed_float3* v1 = reinterpret_cast<const device packed_float3*>(vb + ix.y * 6);
      const device packed_float3* v2 = reinterpret_cast<const device packed_float3*>(vb + ix.z * 6);
      lp = float3(v0[0]) * w3.x + float3(v1[0]) * w3.y + float3(v2[0]) * w3.z;
      n = normalize((I.normalM * float4(float3(v0[1]) * w3.x + float3(v1[1]) * w3.y + float3(v2[1]) * w3.z, 0.0)).xyz);
   }
   alpha *= mapSample(maps[int(I.mat.mapOpacity) - 1], mx, mapBase(mx, uv, lp), n, float3(0.0), float3(0.0), 0.0).r;
   }
   if (alpha >= 1.0) return false;
   // Part coverage by chance: the same draw however often the walk meets this triangle.
   return alpha < (cutAt > 0.0 ? cutAt : float(pcg(salt ^ (prim * 0x9e3779b9u)) >> 8) / 16777216.0);
}
template <typename Q> bool cutWalk(thread Q& q, constant RInst* inst, array<texture2d<float>, 64> maps, uint salt)
{
   while (q.next())
   {
      const uint g = q.get_candidate_geometry_id(), e = q.get_candidate_instance_id();
      const uint id = g == 0u ? e : as_type<uint>(inst[e].normalM[3][3]) + g;
      if (!cutOpen(inst[id], maps, q.get_candidate_primitive_id(), q.get_candidate_triangle_barycentric_coord(), salt + id)) q.commit_triangle_intersection();
   }
   return q.get_committed_intersection_type() == intersection_type::triangle;
}
#endif
PtHit ptTrace(instance_acceleration_structure tlas, constant RInst* inst, array<texture2d<float>, 64> maps, ray r, uint mask, uint salt)
{
   PtHit o; o.type = intersection_type::none; o.distance = 0.0; o.primitive_id = 0u; o.geometry_id = 0u; o.instance_id = 0u; o.triangle_barycentric_coord = float2(0.0);
#if __METAL_VERSION__ >= 240
   if (kCut)
   {
      intersection_params ip; ip.assume_geometry_type(geometry_type::triangle);
      intersection_query<triangle_data, instancing> q; q.reset(r, tlas, mask, ip);
      if (cutWalk(q, inst, maps, salt))
      {
         o.type = intersection_type::triangle; o.distance = q.get_committed_distance(); o.primitive_id = q.get_committed_primitive_id();
         o.geometry_id = q.get_committed_geometry_id(); o.instance_id = q.get_committed_instance_id(); o.triangle_barycentric_coord = q.get_committed_triangle_barycentric_coord();
      }
      return o;
   }
#endif
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   const intersection_result<triangle_data, instancing> h = it.intersect(r, tlas, mask);
   if (h.type == intersection_type::triangle)
   {
      o.type = h.type; o.distance = h.distance; o.primitive_id = h.primitive_id; o.geometry_id = h.geometry_id; o.instance_id = h.instance_id;
      o.triangle_barycentric_coord = h.triangle_barycentric_coord;
   }
   return o;
}
float3 ptEvalAniso(float3 n, float3 t, float3 b, float3 V, float3 L, float3 base, float metal, float ax, float ay, float3 f0, float2 w, float3 ms, thread float& pdf, float diffRough = 0.0)
{
   const float nL = dot(n, L);
   if (nL <= 1e-6) { pdf = 0.0; return float3(0.0); }
   const float nV = max(dot(n, V), 1e-4);
   const float3 H = normalize(V + L);
   const float nH = max(dot(n, H), 0.0), vH = max(dot(V, H), 1e-4);
   const float D = ptDAniso(nH, dot(t, H), dot(b, H), ax, ay);
   const float Vis = ptVisAniso(nV, dot(t, V), dot(b, V), nL, dot(t, L), dot(b, L), ax, ay);
   const float3 F = ptF(vH, f0);
   const float3 fr = D * Vis * F * ms * w.y + (float3(1.0) - F) * (1.0 - metal) * base * (w.x * orenNayar(n, V, L, nV, nL, diffRough));
   const float2 p = ptProbs(f0, metal, nV);
   pdf = p.x * D * ptG1Aniso(nV, dot(t, V), dot(b, V), ax, ay) / max(4.0 * nV, 1e-6) + p.y * nL / 3.14159265;
   return fr * nL;
}
// Settle's shadow ray: it passes cut-outs and see-through surfaces as the camera ray does (opacity and the opacity
// map against the cutoff, or by chance below 1), so a leaf's holes let light through as in Cycles.
bool occludedAlpha(instance_acceleration_structure tlas, constant RInst* inst, array<texture2d<float>, 64> maps,
                   float3 o, float3 d, float tmax, float eps, thread uint& seed, int li = -1)
{
   if (kPlain) // the first thing met settles it
   {
#if __METAL_VERSION__ >= 240
      if (kCut)
      {
         intersection_params ip; ip.assume_geometry_type(geometry_type::triangle); ip.accept_any_intersection(true);
         intersection_query<triangle_data, instancing> q; q.reset(ray(o, d, 0.0, tmax), tlas, 1, ip);
         return cutWalk(q, inst, maps, pcg(seed));
      }
#endif
      return occluded(tlas, o, d, tmax);
   }
   for (int k = 0; k < 16; k++)
   {
      ray r(o, d, 0.0, tmax);
      const PtHit h = ptTrace(tlas, inst, maps, r, 1, pcg(seed) + uint(k));
      if (h.type != intersection_type::triangle) return false;
      constant RInst& I = inst[recOf(inst, h)];
      if (noShadowBy(inst, recOf(inst, h), li)) // row 4.2: shadow linking, this object lets the light through
      {
         o += d * (h.distance + eps); tmax -= h.distance + eps;
         if (tmax <= 0.0) return false;
         continue;
      }
      if (cutBy(I)) return true; // its holes were passed on the way
      float alpha = 1.0 - I.mat.clear;
      if (I.mat.mapOpacity > 0.5)
      {
         const device uint* ib = reinterpret_cast<const device uint*>(I.ib);
         const device float* vb = reinterpret_cast<const device float*>(I.vb);
         const uint3 ix = uint3(ib[h.primitive_id * 3], ib[h.primitive_id * 3 + 1], ib[h.primitive_id * 3 + 2]);
         const float2 bc = h.triangle_barycentric_coord;
         const float3 w3 = float3(1.0 - bc.x - bc.y, bc.x, bc.y);
         float2 uv = float2(0.0);
         if (I.uvb != 0)
         {
            const device float* uvp = reinterpret_cast<const device float*>(I.uvb);
            uv = float2(uvp[ix.x * 2], uvp[ix.x * 2 + 1]) * w3.x + float2(uvp[ix.y * 2], uvp[ix.y * 2 + 1]) * w3.y
               + float2(uvp[ix.z * 2], uvp[ix.z * 2 + 1]) * w3.z;
         }
         const float3 lp = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]) * w3.x
                         + float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]) * w3.y
                         + float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]) * w3.z;
         const float3 nl = float3(vb[ix.x * 6 + 3], vb[ix.x * 6 + 4], vb[ix.x * 6 + 5]) * w3.x
                         + float3(vb[ix.y * 6 + 3], vb[ix.y * 6 + 4], vb[ix.y * 6 + 5]) * w3.y
                         + float3(vb[ix.z * 6 + 3], vb[ix.z * 6 + 4], vb[ix.z * 6 + 5]) * w3.z;
         const float3 n = normalize((I.normalM * float4(nl, 0.0)).xyz);
         const MapX mx = mapX(I.mat);
         alpha *= mapSample(maps[int(I.mat.mapOpacity) - 1], mx, mapBase(mx, uv, lp), n, float3(0.0), float3(0.0), 0.0).r;
      }
      if (!(alpha < 1.0 && alpha < (I.mat.alphaCutoff > 0.0 ? I.mat.alphaCutoff : rnd(seed)))) return true;
      o += d * (h.distance + eps); tmax -= h.distance + eps;
      if (tmax <= 0.0) return false;
   }
   return true;
}
// Light the walls already know (row 10x): after the first diffuse or haze bounce a path only has to learn how bright
// the place it lands on is, and thousands of paths ask that of the same few places. A hash grid of cells (a size that
// grows with the distance from the eye, one of six facings, one instance) keeps the mean light leaving each; a path
// that lands on a cell with enough samples takes it and ends, one in 16 goes on so the mean keeps improving.
// Slot: key, count, r, g, b (fixed point).
constant uint kLcSlots = 1u << 20;
constant float kLcScale = 1024.0;
constant float kLcCell = 0.015;
uint lcMix(uint h) { h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; return h ^ (h >> 16); }
int lcFind(device atomic_uint* lc, float3 p, float3 n, float cell, int lv, uint iid, bool add); // below
float lcSize(float3 p, float3 eye, thread int& lv) { lv = int(ceil(log2(max(distance(p, eye) * kLcCell, 1e-5)))); return exp2(float(lv)); }
// The mean light leaving a cell, or false when it is not known well yet (or this path is one that keeps learning).
// The place is jittered (j, in the surface), so the edges of the cells blur into each other.
bool lcRead(device atomic_uint* lc, float3 p, float3 n, float3 j, float cell, int lv, uint iid, thread uint& seed, thread float3& v)
{
   const int s = lcFind(lc, p + (j - n * dot(j, n)) * cell, n, cell, lv, iid, false);
   if (s < 0) return false;
   const uint c = atomic_load_explicit(&lc[s + 1], memory_order_relaxed);
   if (c < 4u || rnd(seed) < (c < 32u ? 0.0625 : 0.015625)) return false;
   v = float3(float(atomic_load_explicit(&lc[s + 2], memory_order_relaxed)), float(atomic_load_explicit(&lc[s + 3], memory_order_relaxed)),
              float(atomic_load_explicit(&lc[s + 4], memory_order_relaxed))) / (kLcScale * float(c));
   return true;
}
int lcOpen(device atomic_uint* lc, float3 p, float3 n, float cell, int lv, uint iid)
{
   const int s = lcFind(lc, p, n, cell, lv, iid, true);
   return s >= 0 && atomic_load_explicit(&lc[s + 1], memory_order_relaxed) > 60000u ? -1 : s; // the sums stay in 32 bits
}
int lcFind(device atomic_uint* lc, float3 p, float3 n, float cell, int lv, uint iid, bool add)
{
   const int3 q = int3(floor(p / cell));
   const float3 a = abs(n);
   const uint face = a.x > a.y && a.x > a.z ? (n.x > 0.0 ? 0u : 1u) : a.y > a.z ? (n.y > 0.0 ? 2u : 3u) : (n.z > 0.0 ? 4u : 5u);
   const uint h = lcMix(uint(q.x) + lcMix(uint(q.y) + lcMix(uint(q.z) + lcMix(face + 8u * uint(lv + 64) + 4096u * iid))));
   const uint key = max(lcMix(h ^ 0x9e3779b9u), 1u);
   for (uint k = 0; k < 8u; k++)
   {
      const uint s = ((h + k) & (kLcSlots - 1u)) * 5u;
      uint have = atomic_load_explicit(&lc[s], memory_order_relaxed);
      if (have == key) return int(s);
      if (have != 0u) continue;
      if (!add) return -1;
      if (atomic_compare_exchange_weak_explicit(&lc[s], &have, key, memory_order_relaxed, memory_order_relaxed) || have == key) return int(s);
   }
   return -1;
}
// A light sample waiting for its shadow ray. Offers are drawn by weight (a one-slot reservoir), so the kept one over its
// chance is the sum of them all, on average.
struct ShOffer { float3 o, d, C; float tmax, keep, w; int li; }; // keep: what a blocked ray still lets by (1: no shadow)
void shOffer(thread ShOffer& s, float3 o, float3 d, float tmax, float3 C, float keep, int li, thread uint& seed)
{
   const float w = max(C.x, max(C.y, C.z));
   if (!(w > 0.0)) return;
   const bool first = s.w <= 0.0;
   s.w += w;
   if (first || rnd(seed) * s.w < w) { s.o = o; s.d = d; s.C = C; s.tmax = tmax; s.keep = keep; s.li = li; }
}
// One lamp's light on p, before any shadow: a point on it (uv, for lamps with a size), the way to it and how far.
float3 ptLamp(constant LightU* LL, int count, int li, float3 p, float2 uv, float unlit, thread float3& ld, thread float& tmax)
{
   constant LightU& Lt = LL[li]; // row 5.6: all N lights
   const int type = int(Lt.vec.w);
   float atten = (type == 3 || unlitBy(unlit, li)) ? 0.0 : 1.0; // ambient arrives through the bounces; row 4.2: linking
   tmax = 1e4;
   if (type == 1 || type == 4 || type == 5)
   {
      float3 lp = Lt.vec.xyz;
      if (type == 5)
      {
         // Area: a uniform point on the rectangle (Render 3D's basis), cosine at the light below.
         float3 rgt = cross(float3(0.0, 1.0, 0.0), Lt.aim.xyz);
         rgt = dot(rgt, rgt) < 1e-4 ? float3(1.0, 0.0, 0.0) : normalize(rgt);
         const float3 upv = cross(Lt.aim.xyz, rgt);
         const float u1 = uv.x, u2 = uv.y;
         const float3 ao = areaOffset(Lt.spot.x, u1, u2);
         lp += rgt * (ao.x * Lt.spot.z) + upv * (ao.y * Lt.spot.w);
      }
      const float3 tl = lp - p; const float dist = length(tl);
      ld = tl / max(dist, 1e-4); tmax = max(dist - 0.01, 0.0);
      atten *= lightFalloff(dist, Lt.terms.z);
      if (Lt.terms.w > 0.0 && dist > Lt.terms.w) atten = 0.0;
      if (type == 4)
      {
         const float cosCur = spotCos(-ld, Lt.aim.xyz, Lt.spot.x), cosOuter = cos(abs(Lt.spot.x) * 0.017453292);
         const float smoothW = (1.0 - cosOuter) * Lt.spot.y;
         float sa = cosCur > cosOuter ? cosCur : 0.0;
         if (smoothW > 0.0) sa *= smoothstep(0.0, smoothW, cosCur - cosOuter);
         atten *= sa;
      }
      if (type == 5) { const float cl = dot(-ld, Lt.aim.xyz); atten *= max(cl, 0.0) * areaSpreadK(Lt.spot.y, cl); }
      else atten *= iesK(LL, count, Lt.spot.w, Lt.aim.xyz, -ld);
   }
   else
   {
      ld = normalize(Lt.vec.xyz);
      if ((type == 0 || type == 2) && Lt.spot.x > 0.0)
      {
         // A sun disc: a uniform direction in its cone (radiance spread so the irradiance stays the light's own).
         const float cm = cos(Lt.spot.x * 0.5 * 0.017453292);
         const float ct = 1.0 - uv.x * (1.0 - cm), st = sqrt(max(1.0 - ct * ct, 0.0)), ph = 6.28318530718 * uv.y;
         const float3 ax = abs(ld.y) < 0.99 ? normalize(cross(ld, float3(0.0, 1.0, 0.0))) : float3(1.0, 0.0, 0.0);
         ld = normalize(ld * ct + (ax * cos(ph) + cross(ld, ax) * sin(ph)) * st);
      }
   }
   return Lt.color.xyz * atten;
}
// Settle's next-event pick. A few candidates, spread evenly over the emissive triangles (by power) and over the lamps, are
// weighed by the light each would bring here unshadowed, and one is kept in proportion (resampled importance sampling,
// Talbot 2005): the lamp overhead wins over the hundred far ones, and one shadow ray still serves. nP: the surface's
// facing, or 0 where light counts from every side (haze, hair, leaves). pL > 0: an emitter, its solid-angle pdf before
// the choice. V and gw (GGX alpha, diffuse share, specular share, n.V): the shine a lamp would leave counts in its weight,
// so a polished surface asks the lamp it mirrors. Emitters leave that to the bounce (MIS). Le carries the choice's weight, so the caller's power heuristic (Le pL / (pL^2 + pB^2)) stays as it was.
constant int kPickEm = 4, kPickLamp = 16;
void ptPickLight(constant FrameU& f, constant LightU* LL, const device EmTri* ems, int nEm, float pEm, int count, float3 p, float3 nP, thread Lds& seed,
                 thread float3& ld, thread float3& Le, thread float& tmax, thread float& pL, thread float2& lterms, float unlit, thread int& lix, float3 V = float3(0.0), float4 gw = float4(1.0, 1.0, 0.0, 1.0))
{
   lix = -1;
   if (nEm <= 0 && count <= 0) return;
   const float r = rnd(seed); float x = rnd(seed); const float u1 = rnd(seed), u2 = rnd(seed), su = sqrt(u1);
   const bool side = any(nP != 0.0);
   float wS = 0.0, ph = 0.0;
   const int mE = min(nEm, kPickEm);
   for (int k = 0; k < mE; k++)
   {
      const float rk = (r + float(k)) / float(mE);
      int lo = 0, hi = nEm - 1;
      while (lo < hi) { const int mid = (lo + hi) / 2; if (ems[mid].p0.w < rk) lo = mid + 1; else hi = mid; }
      const EmTri t = ems[lo];
      const float3 tl = t.p0.xyz + t.e1.xyz * (su * (1.0 - u2)) + t.e2.xyz * (su * u2) - p;
      const float dist = length(tl); const float3 cd = tl / max(dist, 1e-6);
      const float3 gn = cross(t.e1.xyz, t.e2.xyz);
      const float cosL = abs(dot(gn, cd)) / max(length(gn), 1e-12);
      const float want = maxc(t.em.xyz) * (side ? max(dot(nP, cd), 0.0) * (gw.y + gw.z) / 3.14159265 : 1.0);
      if (!(cosL > 1e-4 && t.e1.w > 0.0 && want > 0.0)) continue;
      const float pA = t.e1.w * dist * dist / cosL, w = want / (pA * float(mE));
      wS += w; const float q = w / wS;
      if (x < q) { x /= q; ld = cd; Le = t.em.xyz; tmax = max(dist * (1.0 - 1e-3) - f.shQ.w, 0.0); pL = pEm * pA; ph = want; }
      else x = (x - q) / max(1.0 - q, 1e-6);
   }
   const int mL = min(count, kPickLamp);
   for (int k = 0; k < mL; k++)
   {
      const int li = mL == count ? k : min(int((r + float(k)) / float(mL) * float(count)), count - 1);
      float3 cd = float3(0.0, 1.0, 0.0); float ct = 0.0;
      const float3 c = ptLamp(LL, count, li, p, float2(u1, u2), unlit, cd, ct);
      float want = maxc(c);
      if (side)
      {
         const float nL = max(dot(nP, cd), 0.0);
         want *= nL * (gw.y / 3.14159265 + (gw.z > 0.0 && nL > 0.0 ? gw.z * (0.02 + ptD(max(dot(nP, normalize(V + cd)), 0.0), gw.x) * ptVis(gw.w, nL, gw.x)) : 0.0));
      }
      if (!(want > 0.0)) continue;
      const float w = want * float(count) / float(mL);
      wS += w; const float q = w / wS;
      if (x < q)
      {
         x /= q; ld = cd; Le = c; tmax = ct; ph = want;
         lterms = LL[li].terms.xy;
         pL = LL[li].color.w > 0.5 ? -2.0 : -1.0; // -2: a light set to cast no shadow
         lix = LL[li].color.w < -0.5 ? li : -1; // row 4.2: some objects let it through
      }
      else x = (x - q) / max(1.0 - q, 1e-6);
   }
   if (wS > 0.0) Le *= wS / ph * (pL > 0.0 ? pL : 1.0);
}
// Translucency's lobes: the specular on the lit side, the diffuse share passed through to the far side (cosine there).
float3 ptEvalT(float3 n, float3 V, float3 L, float3 base, float metal, float rough, float3 f0, float2 w, float3 ms, thread float& pdf)
{
   const float nL = dot(n, L), nV = max(dot(n, V), 1e-4);
   const float2 p = ptProbs(f0, metal, nV);
   if (nL > 1e-6)
   {
      const float3 fs = ptEval(n, V, L, base, metal, rough, f0, float2(0.0, w.y), ms, pdf);
      pdf -= p.y * nL / 3.14159265; // the diffuse half of the mixture lives on the far side here
      return fs;
   }
   const float3 Fv = ptF(nV, f0);
   pdf = p.y * (-nL) / 3.14159265;
   return (float3(1.0) - Fv) * (1.0 - metal) * base * (w.x / 3.14159265) * (-nL);
}
// Three running sums (the denoiser's inputs, Render3DDenoise.h): radiance + hits, first-hit albedo + luminance^2,
// first-hit normal + distance.
struct PtOut { float4 acc [[color(0)]]; float4 aux [[color(1)]]; float4 gd [[color(2)]]; };
// The HDRI as a light (PBRT's piecewise-constant 2D distribution; Veach 1997 for the MIS). `cdf` is built on the CPU
// from the map's luminance times sin(theta) on an NX x NY grid: rows 0..NY-1 hold each row's cumulative chance
// over x, row NY the cumulative chance over rows, rows NY+1.. each cell's density over the unit uv square.
// envPick draws a direction in proportion to the sky's light; envPdf is the chance (per solid angle) envPick
// would give a direction, for weighting a bounce that reaches the sky by itself.
float3 envPick(constant FrameU& f, texture2d<float> cdf, float2 u, thread float& pdf)
{
   const int NX = int(cdf.get_width()), NY = (int(cdf.get_height()) - 1) / 2;
   int lo = 0, hi = NY - 1;
   for (int i = 0; i < 12 && lo < hi; i++) { const int mid = (lo + hi) / 2; if (cdf.read(uint2(mid, NY)).r < u.y) lo = mid + 1; else hi = mid; }
   const int y = lo;
   const float m0 = y > 0 ? cdf.read(uint2(y - 1, NY)).r : 0.0, m1 = cdf.read(uint2(y, NY)).r;
   lo = 0; hi = NX - 1;
   for (int i = 0; i < 12 && lo < hi; i++) { const int mid = (lo + hi) / 2; if (cdf.read(uint2(mid, y)).r < u.x) lo = mid + 1; else hi = mid; }
   const int x = lo;
   const float c0 = x > 0 ? cdf.read(uint2(x - 1, y)).r : 0.0, c1 = cdf.read(uint2(x, y)).r;
   // the leftover of each random number places the sample inside its cell
   const float2 uv = float2((float(x) + clamp((u.x - c0) / max(c1 - c0, 1e-12), 0.0, 1.0)) / float(NX),
                            (float(y) + clamp((u.y - m0) / max(m1 - m0, 1e-12), 0.0, 1.0)) / float(NY));
   const float th = uv.y * 3.14159265359, ph = (uv.x - 0.5) * 6.28318530718 - f.envm.y, st = sin(th);
   pdf = cdf.read(uint2(x, NY + 1 + y)).r / (19.7392088 * max(st, 1e-4)); // 2 pi^2 sin(theta): uv square to solid angle
   return float3(st * cos(ph), cos(th), st * sin(ph)); // sampleEnv's lookup, inverted
}
float envPdf(constant FrameU& f, texture2d<float> cdf, float3 dir)
{
   const int NX = int(cdf.get_width()), NY = (int(cdf.get_height()) - 1) / 2;
   const float2 uv = float2(fract((atan2(dir.z, dir.x) + f.envm.y) / 6.28318530718 + 0.5), acos(clamp(dir.y, -1.0, 1.0)) / 3.14159265359);
   const int x = min(int(uv.x * float(NX)), NX - 1), y = min(int(uv.y * float(NY)), NY - 1);
   return cdf.read(uint2(x, NY + 1 + y)).r / (19.7392088 * max(sqrt(max(1.0 - dir.y * dir.y, 0.0)), 1e-4));
}
// Row 5.3: one homogeneous medium in a box. fogSpan is the part of o + d t, t in [0, tmax], inside it.
float2 fogSpan(constant PtU& u, float3 o, float3 d, float tmax)
{
   return boxSpan(u.fogLo.xyz, u.fogHi.xyz, o, d, tmax);
}
// Absorption per channel (water takes red first): it never scatters, so it is a plain weight on every stretch.
float3 fogAbs(constant PtU& u) { return float3(u.fog.w, u.fogLo.w, u.fogHi.w); }
// Drifting murk: two octaves of value noise, stretched so clear pockets and thick ones both show, scale the haze's
// density (never above its peak, which the free flight tracks against). Absorption stays even: it is the water itself.
float fogNoise(float3 p)
{
   const float3 i = floor(p), f = p - i, w = f * f * (3.0 - 2.0 * f);
   const int3 c = int3(i);
   float v[8];
   for (int z = 0; z < 2; z++) // the inner hashes are shared by the corners: 14 instead of 24
   {
      const uint hz = pcg(uint(c.z + z));
      for (int y = 0; y < 2; y++)
      {
         const uint hy = pcg(uint(c.y + y) + hz);
         v[z * 4 + y * 2] = float(pcg(uint(c.x) + hy) >> 8) / 16777216.0;
         v[z * 4 + y * 2 + 1] = float(pcg(uint(c.x + 1) + hy) >> 8) / 16777216.0;
      }
   }
   return mix(mix(mix(v[0], v[1], w.x), mix(v[2], v[3], w.x), w.y), mix(mix(v[4], v[5], w.x), mix(v[6], v[7], w.x), w.y), w.z);
}
float fogMurk(constant PtU& u, float3 p)
{
   const float s = fogShape(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, p);
   if (u.fogN.x <= 0.0 || s <= 0.0) return s;
   const float n = 0.65 * fogNoise(p * u.fogN.y) + 0.35 * fogNoise(p * u.fogN.y * 2.17 + 19.3);
   return s * mix(1.0, smoothstep(0.25, 0.75, n), u.fogN.x);
}
float fogMurkDepth(constant PtU& u, float3 o, float3 d, float2 s)
{
   if (u.fogN.x <= 0.0) return fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, 1.0, o, d, s);
   const float len = max(s.y - s.x, 0.0), st = len / 12.0; float acc = 0.0;
   if (len > 0.0) for (int k = 0; k < 12; k++) acc += fogMurk(u, o + d * (s.x + (float(k) + 0.5) * st));
   return acc * st;
}
float3 fogTr(constant PtU& u, float3 o, float3 d, float tmax)
{
   const float3 sig = u.fog.x + fogAbs(u);
   if (!any(sig > 0.0)) return float3(1.0);
   const float2 s = fogSpan(u, o, d, tmax);
   if (u.fogN.x <= 0.0) return exp(-sig * fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, 1.0, o, d, s));
   return exp(-u.fog.x * fogMurkDepth(u, o, d, s) - fogAbs(u) * fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, 1.0, o, d, s));
}
float3 hgSample(float3 w, float g, float u1, float u2)
{
   float c = 1.0 - 2.0 * u1;
   if (abs(g) > 1e-3) { const float q = (1.0 - g * g) / (1.0 - g + 2.0 * g * u1); c = (1.0 + g * g - q * q) / (2.0 * g); }
   c = clamp(c, -1.0, 1.0);
   const float st = sqrt(max(0.0, 1.0 - c * c)), ph = 6.28318530718 * u2;
   const float3 t = normalize(cross(w, abs(w.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0)));
   return normalize(t * (st * cos(ph)) + cross(w, t) * (st * sin(ph)) + w * c);
}
// Row 4.4: caustics in settle. Light reaching a surface through glass (a sun through a ball, through water) is
// carried by photons: each settle pass sends kCausN of them from every shadow-casting light at the glass's bounding
// disc, through its reflections and refractions, onto the first other surface, where their irradiance lands in a hash
// grid. Settle reads it at each diffuse hit (the camera's straight shadow ray stays blocked, as before). Cells are
// squares of side h in the plane across the surface's main axis (bins of 4h along it, keyed by axis and side), so a
// floor at any height keeps its photons, and the stored value is already irradiance (flux x |n axis| / h^2).
constant uint kCausCells = 1u << 19;
uint causKey(float3 p, float3 n, float h, float2 jit)
{
   const float3 an = abs(n);
   const int a = an.x >= an.y && an.x >= an.z ? 0 : (an.y >= an.z ? 1 : 2);
   const int ua = a == 0 ? 1 : 0, va = a == 2 ? 1 : 2;
   const int3 c = int3(int(floor(p[ua] / h + jit.x)), int(floor(p[va] / h + jit.y)), int(floor(p[a] / (4.0 * h) + 0.5)));
   const uint side = uint(a) * 2u + (n[a] < 0.0 ? 1u : 0u);
   return pcg(uint(c.x) * 73856093u ^ pcg(uint(c.y) * 19349663u ^ pcg(uint(c.z) * 83492791u + side))) | 1u;
}
float causAxisCos(float3 n) { const float3 an = abs(n); return max(an.x, max(an.y, an.z)); }
float3 causGet(const device uint* g, uint key)
{
   uint s = pcg(key ^ 0x9e3779b9u) & (kCausCells - 1u);
   for (int t = 0; t < 8; t++, s = (s + 1u) & (kCausCells - 1u))
   {
      const uint k = g[s * 4u];
      if (k == key) return float3(g[s * 4u + 1u], g[s * 4u + 2u], g[s * 4u + 3u]) * (1.0 / 4096.0);
      if (k == 0u) break;
   }
   return float3(0.0);
}
void causAdd(device atomic_uint* g, uint key, float3 e)
{
   uint s = pcg(key ^ 0x9e3779b9u) & (kCausCells - 1u);
   for (int t = 0; t < 8; t++, s = (s + 1u) & (kCausCells - 1u))
   {
      uint k = atomic_load_explicit(&g[s * 4u], memory_order_relaxed);
      for (int r = 0; r < 4 && k == 0u; r++)
      {
         uint ex = 0u;
         if (atomic_compare_exchange_weak_explicit(&g[s * 4u], &ex, key, memory_order_relaxed, memory_order_relaxed)) k = key;
         else k = ex;
      }
      if (k != key) continue;
      const uint3 q = uint3(clamp(e * 4096.0, float3(0.0), float3(16777216.0)));
      for (int c = 0; c < 3; c++) if (q[c] > 0u) atomic_fetch_add_explicit(&g[s * 4u + 1u + uint(c)], q[c], memory_order_relaxed);
      return;
   }
}
// c: the glass's bounding sphere (centre, radius); info: x cell side h, y photons per pass, z pass index, w light count
struct CausU { float4 c; float4 info; };
fragment float4 caus_fs(SkyOut in [[stage_in]], constant FrameU& f [[buffer(1)]], constant CausU& u [[buffer(0)]],
                        constant RTArgs& rtArgs [[buffer(3)]], constant RInst* inst [[buffer(4)]], constant LightU* LL [[buffer(6)]],
                        device atomic_uint* grid [[buffer(7)]], constant PtU& pu [[buffer(2)]])
{
   const uint2 px = uint2(in.pos.xy);
   const uint id = px.x + 256u * px.y;
   Lds qs = { uint(u.info.z), pcg(id * 747796405u + 1u), 0u, 0u, pcg(id ^ pcg(uint(u.info.z) * 2654435761u + 7u)) };
   const int count = int(u.info.w);
   if (count <= 0) return float4(0.0);
   const int li = min(int(rnd(qs) * float(count)), count - 1);
   constant LightU& Lt = LL[li];
   const int type = int(Lt.vec.w);
   if (type == 3 || Lt.color.w > 0.5) return float4(0.0); // ambient, or a light whose shadows are off (glass already lets it through)
   const float3 axis = (type == 1 || type == 4 || type == 5) ? normalize(Lt.vec.xyz - u.c.xyz) : normalize(Lt.vec.xyz);
   const float3 ax = abs(axis.y) < 0.99 ? normalize(cross(axis, float3(0.0, 1.0, 0.0))) : float3(1.0, 0.0, 0.0), ay = cross(axis, ax);
   const float rr = u.c.w * sqrt(rnd(qs)), ph = 6.28318530718 * rnd(qs);
   const float3 xd = u.c.xyz + (ax * cos(ph) + ay * sin(ph)) * rr;
   float3 ld = float3(0.0, 1.0, 0.0), Le = float3(0.0); float tmax = 0.0, pL = -1.0; float2 lterms = float2(1.0); int lix = -1;
   ldsEvent(qs);
   ptPickLight(f, LL + li, nullptr, 0, 0.0, 1, xd, float3(0.0), qs, ld, Le, tmax, pL, lterms, 0.0, lix);
   if (!any(Le > 0.0)) return float4(0.0);
   // Flux through this photon's share of the disc: irradiance across the light direction x the disc's slant x area.
   float3 T = Le * lterms.x * max(dot(ld, axis), 0.0) * (3.14159265 * u.c.w * u.c.w) * float(count) / u.info.y;
   float3 o = xd + ld * min(tmax, 100.0), d = -ld;
   bool spec = false;
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   for (int b = 0; b < 8; b++)
   {
      ldsEvent(qs);
      intersection_result<triangle_data, instancing> h = it.intersect(ray(o, d, 0.0, 1e4), rtArgs.tlas, 1);
      if (h.type != intersection_type::triangle) break;
      T *= fogTr(pu, o, d, h.distance); // the medium dims the photon as it dims the light it stands in for
      constant RInst& I = inst[recOf(inst, h)];
      const device uint* ib = reinterpret_cast<const device uint*>(I.ib);
      const device float* vb = reinterpret_cast<const device float*>(I.vb);
      const uint3 ix = uint3(ib[h.primitive_id * 3], ib[h.primitive_id * 3 + 1], ib[h.primitive_id * 3 + 2]);
      const float2 bc = h.triangle_barycentric_coord;
      const float3 w3 = float3(1.0 - bc.x - bc.y, bc.x, bc.y);
      const float3 nl = float3(vb[ix.x * 6 + 3], vb[ix.x * 6 + 4], vb[ix.x * 6 + 5]) * w3.x
                      + float3(vb[ix.y * 6 + 3], vb[ix.y * 6 + 4], vb[ix.y * 6 + 5]) * w3.y
                      + float3(vb[ix.z * 6 + 3], vb[ix.z * 6 + 4], vb[ix.z * 6 + 5]) * w3.z;
      float3 n = normalize((I.normalM * float4(nl, 0.0)).xyz);
      const bool backHit = dot(n, d) > 0.0;
      if (backHit) n = -n;
      const float3 p = o + d * h.distance;
      if (noShadowBy(inst, recOf(inst, h), shLink(Lt, li))) { o = offRay(p, -n); continue; } // row 4.2: passes this light
      const float glW = clamp(I.mat.transmission, 0.0, 1.0) * (1.0 - clamp(I.mat.metallic, 0.0, 1.0));
      if (glW > 0.0 && rnd(qs) < glW)
      {
         const float ta = max(0.002, clamp(I.mat.roughness, 0.0, 1.0) * clamp(I.mat.roughness, 0.0, 1.0));
         const float3 V = -d, Hm = ggxSampleH(n, ta, rnd(qs), rnd(qs));
         const float cosI = dot(V, Hm);
         if (cosI <= 1e-5) break;
         const float ior = max(I.mat.ior, 1.0001), eta = backHit ? ior : 1.0 / ior;
         float3 nd; bool thru = false;
         if (rnd(qs) < ptFd(cosI, eta)) { nd = reflect(d, Hm); if (dot(n, nd) <= 0.0) break; }
         // Refraction also takes eta^2: the adjoint of the camera side's glass, which (as Cycles') leaves radiance's
         // 1/eta^2 out, so photons and camera paths agree; a closed body's two crossings cancel it.
         else { nd = refract(d, Hm, eta); if (dot(nd, nd) < 1e-6 || dot(n, nd) >= 0.0) break; T *= float3(I.mat.base) * (eta * eta); thru = true; }
         const float gV = max(abs(dot(n, V)), 1e-4), gL = max(abs(dot(n, nd)), 1e-4), gH = max(dot(n, Hm), 1e-4);
         T *= min(cosI * ptG1(gV, ta) * ptG1(gL, ta) / (gV * gH), 4.0);
         o = offRay(p, thru ? -n : n); d = normalize(nd); spec = true;
         continue;
      }
      if (I.mat.clear > 0.0 && rnd(qs) < I.mat.clear) { o = offRay(p, -n); continue; } // see-through surfaces pass it
      if (spec) causAdd(grid, causKey(p, n, u.info.x, float2(0.0)), T * causAxisCos(n) / (u.info.x * u.info.x));
      break;
   }
   return float4(0.0);
}
// Writes its three pictures as textures, not attachments: a settle pass is cut into many small scissored jobs, and a
// pass with attachments would load and store the whole picture for each one.
fragment void pt_fs(SkyOut in [[stage_in]], constant FrameU& f [[buffer(1)]], constant PtU& u [[buffer(0)]],
                      constant RTArgs& rtArgs [[buffer(3)]], constant RInst* inst [[buffer(4)]], const device EmTri* ems [[buffer(5)]],
                      constant LightU* LL [[buffer(6)]], const device uint* caus [[buffer(7)]], device atomic_uint* lc [[buffer(12)]],
                      texture2d<float> prev [[texture(0)]], texture2d<float> prevAux [[texture(1)]], texture2d<float> prevGd [[texture(2)]],
                      texture2d<float> ecdf [[texture(3)]],
                      texture2d<float, access::write> oAcc [[texture(4)]], texture2d<float, access::write> oAux [[texture(5)]], texture2d<float, access::write> oGd [[texture(6)]],
                      texture2d<float> eLut [[texture(8)]], texture2d<float> et [[texture(9)]],
                      array<texture2d<float>, 64> maps [[texture(10)]])
{
   const uint2 px = uint2(in.pos.xy);
   // An 8x8 block whose own noise is already well under the picture's sits this pass out, so the rays go where the grain is.
   // Its sums grow as if it had taken one more sample like the mean of the others, and its noise is kept as measured:
   // it rejoins as soon as the rest of the picture has caught up.
   if (u.rest.x > 0.0)
   {
      const uint2 b0 = px & ~7u, lim = uint2(prev.get_width(), prev.get_height()) - 1u;
      float e2 = 0.0; bool known = true;
      for (uint k = 0; k < 16u; k++)
      {
         const uint2 q = min(b0 + uint2((k & 3u) * 2u + (k >> 2 & 1u), (k >> 2) * 2u + (k & 1u)), lim);
         const float4 a = prev.read(q);
         if (a.w <= 0.0) continue;
         if (a.w < 4.0) { known = false; break; }
         const float m = dot(a.rgb, float3(0.2126, 0.7152, 0.0722)) / a.w;
         const float re = max(prevAux.read(q).w / a.w - m * m, 0.0) / (a.w - 1.0) / max(m * m, 0.0025);
         e2 += re;
      }
      if (known && e2 < 16.0 * u.rest.x * u.rest.x)
      {
         const float g = (u.info.x + 1.0) / u.info.x;
         float4 a = prev.read(px), x = prevAux.read(px);
         if (a.w > 1.5)
         {
            const float m = dot(a.rgb, float3(0.2126, 0.7152, 0.0722)) / a.w, v = max(x.w / a.w - m * m, 0.0) / (a.w - 1.0);
            x.rgb *= g; x.w = a.w * g * (v * (a.w * g - 1.0) + m * m);
         }
         else x *= g;
         oAcc.write(a * g, px); oAux.write(x, px); oGd.write(prevGd.read(px) * g, px);
         return;
      }
   }
   // Native region/tile support: fpx & fw/fh address the full image while prev/out stay tile-local.
   const uint2 fpx = px + uint2(u.tile.xy);
   const float H = float(prev.get_height());
   const float fw = u.tile.z > 0.0 ? u.tile.z : u.info.w;
   const float fh = u.tile.w > 0.0 ? u.tile.w : H;
   uint seed = pcg(fpx.x + 8192u * fpx.y) ^ pcg(uint(u.info.z) * 2654435761u + 17u);
   Lds qs = { uint(u.info.x), pcg(fpx.x + 8192u * fpx.y), 0u, 0u, pcg(seed ^ 0x5bd1e995u) }; // u.info.x: samples so far
   float2 ndc = float2(2.0 * (float(fpx.x) + rnd(qs)) / fw - 1.0, 2.0 * (float(fpx.y) + rnd(qs)) / fh - 1.0);
   const float2 ndc0 = ndc;
   // Row 6.2 lens: radial distortion k r^2 (lf.w, + pincushion, - barrel) and lateral chromatic
   // aberration (fogC.w): each sample sees one channel through its own scale and counts 3x in that channel.
   float3 chan = float3(1.0);
   if (u.lf.w != 0.0) ndc *= 1.0 + u.lf.w * dot(ndc, ndc);
   if (u.fogC.w != 0.0)
   {
      const int c = min(int(rnd(qs) * 3.0), 2);
      ndc *= 1.0 + u.fogC.w * float(c - 1);
      chan = float3(c == 0 ? 3.0 : 0.0, c == 1 ? 3.0 : 0.0, c == 2 ? 3.0 : 0.0);
   }
   float4 pw = u.invVP * float4(ndc, 1.0, 1.0);
   float3 o = f.eye.xyz;
   float3 d = normalize(pw.xyz / pw.w - o);
   if (u.lens.x > 0.0)
   {
      // Depth of field: a point on the aperture (round, or a polygon of lens.z blades turned by lens.w, stretched by
      // the ratio as Render 3D's bokeh); the ray still meets the focus plane, so it stays sharp there.
      const float3 fp = o + d * (u.lens.y / max(dot(d, u.lf.xyz), 1e-4));
      float2 off;
      // Cat-eye (lu.w): toward the frame's edge the lens barrel clips the aperture by a second disc shifted outward,
      // so out-of-focus highlights turn to lemons; samples outside it are drawn again (up to 8 tries).
      const float2 eye = u.lu.w * ndc0 * float2(u.info.w / H, 1.0) * 0.5;
      for (int tr = 0; tr < 8; tr++)
      {
         const float2 lu = float2(rnd(qs), rnd(qs));
         if (u.lens.z >= 3.0)
         {
            const float seg = 6.2831853 / u.lens.z, a0 = u.lens.w + floor(rnd(qs) * u.lens.z) * seg;
            off = sqrt(lu.x) * mix(float2(cos(a0), sin(a0)), float2(cos(a0 + seg), sin(a0 + seg)), lu.y);
         }
         else
            off = sqrt(lu.x) * float2(cos(6.2831853 * lu.y), sin(6.2831853 * lu.y));
         if (u.lu.w <= 0.0 || length_squared(off - eye) <= 1.0) break;
      }
      off *= u.lr.w >= 1.0 ? float2(1.0 / u.lr.w, 1.0) : float2(1.0, u.lr.w);
      o += (off.x * u.lr.xyz + off.y * u.lu.xyz) * u.lens.x;
      d = normalize(fp - o);
   }
   float3 L = float3(0.0), T = float3(1.0), L0 = float3(0.0);
   float cov = 0.0;
   float3 alb0 = float3(0.0), n0 = float3(0.0); float dist0 = 0.0; // first hit, for the denoiser's guides
   float3 gT = float3(1.0); bool gOpen = true; // through a mirror or clear glass the guides show what is seen in it, tinted
   // What one pixel covers along the path (a ray cone): the micro-surface fades out what is finer.
   const float4 pwX = u.invVP * float4(ndc0 + float2(0.0, 2.0 / H), 1.0, 1.0), pw0 = u.invVP * float4(ndc0, 1.0, 1.0);
   float cone = 0.0, coneA = length(normalize(pwX.xyz / pwX.w - f.eye.xyz) - normalize(pw0.xyz / pw0.w - f.eye.xyz));
   const int maxB = int(u.info.y);
   const int nEm = int(u.em.x); const float pEm = u.em.y;
   float lastPdfB = 0.0; // pdf of the bounce that led here (MIS against emitter sampling)
   float envMis = 0.0; // 1: the hit that sent this bounce also sampled the HDRI as a light, so a miss is weighted against it
   float3 skyK = float3(1.0); // sky scale for the bounce that led here: Render 3D's ambient on the diffuse lobe, 1 on the glossy one (as the raster)
   intersector<triangle_data, instancing> it;
   it.assume_geometry_type(geometry_type::triangle); it.force_opacity(forced_opacity::opaque);
   uint rk = 2u; // which objects this ray sees: RayMask's bit for the kind of bounce that sent it
   int skips = 0; // see-through hits passed this sample
   const bool lcUse = u.fogN.w >= 1.0 || rnd(seed) < u.fogN.w; // false: off shiny surfaces this path only teaches the cache
   bool gath = false; int lcRec = -1; float3 lcT = float3(1.0), lcL = float3(0.0); // light cache: past a wide bounce; the cell this path fills
   // One shadow ray a bounce: the haze, the lamps and the sky each offer their light sample, one is kept in proportion
   // to the light it would bring, and it is traced once at the foot of the loop, where every pixel of a SIMD group
   // meets (three traces in three branches made the group wait at each). `alive` tells a finished path (break) from
   // one that goes on (continue).
   for (int b = 0; b < maxB; b++)
   {
      bool alive = false;
      ShOffer sh; sh.w = 0.0;
      do {
      ldsEvent(qs); // every pass through the loop (a bounce, a see-through skip, a fog scatter) reads fresh dimensions
      ray r(o, d, 0.0, 1e4);
      const PtHit h = ptTrace(rtArgs.tlas, inst, maps, r, rk, pcg(seed) + uint(b));
      if (u.fog.x > 0.0 || any(fogAbs(u) > 0.0))
      {
         // Row 5.3: free flight through the medium (one extinction for all channels, so the weight is the albedo).
         // A scatter takes one light sample with the phase function, then the path goes on along a phase sample.
         const float2 sp = fogSpan(u, o, d, h.type == intersection_type::triangle ? h.distance : 1e4);
         float s = u.fog.x > 0.0 ? sp.x - log(max(1.0 - rnd(qs), 1e-12)) / u.fog.x : 1e9;
         // Row 4.1: a shaped medium is delta tracked (Woodcock) against the peak: a tentative collision is real with
         // the chance density / peak, else the flight goes on. An even box keeps the plain free flight.
         if (u.fog.z > 0.0 || u.fogN.x > 0.0)
            for (int g = 0; g < 64 && sp.y > sp.x && s < sp.y; g++)
            {
               if (rnd(qs) < fogMurk(u, o + d * s)) break;
               s -= log(max(1.0 - rnd(qs), 1e-12)) / u.fog.x;
            }
         if (any(fogAbs(u) > 0.0) && sp.y > sp.x)
            T *= exp(-fogAbs(u) * fogDepth(u.fogLo.xyz, u.fogHi.xyz, u.fog.z, 1.0, o, d, float2(sp.x, min(s, sp.y))));
         // Haze over empty background covers a pixel by the light it stops, known outright: counting the samples that met
         // it left a speckled alpha, which no cleaner sees.
         const bool seen = h.type == intersection_type::triangle || (int(f.envm.x) & 2) != 0; // a surface or the HDRI is behind: full cover
         if (b == 0 && !seen && sp.y > sp.x && u.fog.x > 0.0)
         {
            cov = 1.0 - exp(-u.fog.x * fogMurkDepth(u, o, d, sp));
            alb0 = u.fogC.xyz; n0 = -d; dist0 = 0.5 * (sp.x + sp.y); // the cleaner's guides, the same for every sample
         }
         if (sp.y > sp.x && s < sp.y)
         {
            const float3 pm = o + d * s;
            if (b == 0 && seen) { cov = 1.0; alb0 = u.fogC.xyz; n0 = -d; dist0 = s; }
            T *= u.fogC.xyz;
            // No light cache here: it saved a few percent of the time and left an error that more samples kept.
            float3 ld = float3(0.0, 1.0, 0.0), Le = float3(0.0); float tmax = 0.0, pL = -1.0; float2 lterms = float2(1.0); int lix = -1;
            ptPickLight(f, LL, ems, nEm, pEm, int(f.fld.y + 0.5), pm, float3(0.0), qs, ld, Le, tmax, pL, lterms, 0.0, lix);
            if (any(Le > 0.0))
            {
               const float ph = hgPhase(dot(ld, d), u.fog.y);
               const float3 Lf = T * ph * Le * lterms.x * (pL > 0.0 ? pL / max(pL * pL + ph * ph, 1e-20) : 1.0);
               shOffer(sh, pm, ld, tmax, Lf, pL > 0.0 ? 0.0 : pL > -1.5 ? 1.0 - f.shP.w : 1.0, lix, seed);
            }
            const float3 nd = hgSample(d, u.fog.y, rnd(qs), rnd(qs));
            lastPdfB = hgPhase(dot(nd, d), u.fog.y); envMis = 0.0; skyK = float3(1.0); gath = true; rk = 32u;
            o = pm; d = nd;
            if (b >= 2)
            {
               const float q = clamp(max(T.x, max(T.y, T.z)), 0.05, 0.95);
               if (rnd(qs) > q) break;
               T /= q;
            }
            { alive = true; continue; }
         }
      }
      if (h.type != intersection_type::triangle)
      {
         float wS = 1.0;
         if (envMis > 0.5) { const float pe = envPdf(f, ecdf, d); wS = lastPdfB * lastPdfB / max(lastPdfB * lastPdfB + pe * pe, 1e-20); }
         if (b > 0) L += T * sampleEnv(f, et, d, 0.0) * skyK * wS; // the sky itself; the cosine is in the sampling
         else if ((int(f.envm.x) & 2) != 0) { L = T * sampleEnv(f, et, d, 0.0); cov = 1.0; } // the HDRI as the background
         break;
      }
      if (b == 0) cov = 1.0;
      envMis = 0.0;
      constant RInst& I = inst[recOf(inst, h)];
      const device uint* ib = reinterpret_cast<const device uint*>(I.ib);
      const device float* vb = reinterpret_cast<const device float*>(I.vb);
      const uint3 ix = uint3(ib[h.primitive_id * 3], ib[h.primitive_id * 3 + 1], ib[h.primitive_id * 3 + 2]);
      const float2 bc = h.triangle_barycentric_coord;
      const float3 w3 = float3(1.0 - bc.x - bc.y, bc.x, bc.y);
      const float3 nl = float3(vb[ix.x * 6 + 3], vb[ix.x * 6 + 4], vb[ix.x * 6 + 5]) * w3.x
                      + float3(vb[ix.y * 6 + 3], vb[ix.y * 6 + 4], vb[ix.y * 6 + 5]) * w3.y
                      + float3(vb[ix.z * 6 + 3], vb[ix.z * 6 + 4], vb[ix.z * 6 + 5]) * w3.z;
      float3 n = normalize((I.normalM * float4(nl, 0.0)).xyz);
      const float3 hT = n; // hair: the strand axis
      const bool backHit = dot(n, d) > 0.0;
      if (backHit) n = -n;
      const bool hairM = I.mat.hairRadialNeg < 0.0 && float(h.primitive_id) >= I.mat.hairFrom;
      if (hairM)
      {
         // The ribbon's face toward the ray (the vertex normal is along the strand).
         const float3 p0 = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]);
         const float3 q1 = float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]), q2 = float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]);
         float3 gn = (I.normalM * float4(cross(q1 - p0, q2 - p0), 0.0)).xyz;
         if (dot(gn, gn) > 1e-30) { gn = normalize(gn); n = dot(gn, d) > 0.0 ? -gn : gn; }
      }
      const float3 p = o + d * h.distance;
      float3 base = hairM ? hairAlbedo(float3(I.mat.hairSigma), -I.mat.hairRadialNeg) : float3(I.mat.base) * meshTint(I, ix, w3); float metal = hairM ? 0.0 : clamp(I.mat.metallic, 0.0, 1.0); float rough = clamp(I.mat.roughness, 0.045, 1.0);
      const float3 ns = n; // the surface's own side: ray origins and the light / bounce gates use it, not the mapped normal
      // The cache answers wherever its cells cannot be seen: past a wide bounce. (Letting it answer after
      // a rough metal too was 10% faster and less true: the metal scene's error rose by a sixth.)
      float lcCell = 0.0; int lcLv = 0; const float3 lcN = hairM ? -d : ns; // hair: by the way it is looked at, as haze
      // A cell keeps one light for all views: right for matt surfaces and hair, a little off for shiny ones.
      const bool lcAsk = lcUse || hairM || (metal < 0.3 && rough > 0.35);
      const bool lcCut = I.mat.mapOpacity > 0.5 && !cutBy(I); // a cut-out answers only once the ray is known to meet it (below)
      if (gath && u.em.w >= 0.0 && u.fogN.z > 0.5 && (hairM || I.mat.transmission <= 0.0) && I.mat.clear <= 0.0)
      {
         lcCell = lcSize(p, f.eye.xyz, lcLv);
         float3 v;
         if (h.distance < lcCell * (b >= 2 ? 1.0 : 2.0)) lcCell = 0.0; // a tight corner: its cell reaches round it; deeper bounces in foliage reuse closer cells
         else if (lcAsk && !lcCut && lcRead(lc, p, lcN, float3(rnd(seed), rnd(seed), rnd(seed)) - 0.5, lcCell, lcLv, recOf(inst, h), seed, v)) { L += T * v; break; }
      }
      float3 emMap = float3(1.0); float shW = hairM ? 0.0 : I.mat.sheen, ccW = hairM ? 0.0 : I.mat.coat;
      float specMap = 1.0, transMap = 1.0;
#if FLD_MAT_ANY
      float3 fldEm = float3(0.0); bool fldEmSet = false;
      const bool fldOn = abs(I.mat.program) > 0.5;
#else
      const bool fldOn = false;
#endif
      if (I.mat.mapAlbedo > 0.5 || I.mat.mapRoughness > 0.5 || I.mat.mapMetallic > 0.5 || I.mat.mapNormal > 0.5 || I.mat.mapAo > 0.5 || I.mat.mapEmission > 0.5 || I.mat.mapSheen > 0.5 || I.mat.mapOpacity > 0.5 || I.mat.mapCoat > 0.5 || I.mat.mapTransmission > 0.5 || I.mat.mapSpecular > 0.5 || I.mat.hairShift > 0.5 || fldOn)
      {
         // Maps at the hit, through the mapping: full detail on the camera hit (the jittered samples filter it), a
         // blurred level after a bounce. Normal maps take the triangle's uv tangent frame.
         float2 t0 = float2(0.0), t1 = float2(0.0), t2 = float2(0.0);
         if (I.uvb != 0)
         {
            const device float* uvp = reinterpret_cast<const device float*>(I.uvb);
            t0 = float2(uvp[ix.x * 2], uvp[ix.x * 2 + 1]); t1 = float2(uvp[ix.y * 2], uvp[ix.y * 2 + 1]); t2 = float2(uvp[ix.z * 2], uvp[ix.z * 2 + 1]);
         }
         const float2 uv = t0 * w3.x + t1 * w3.y + t2 * w3.z;
         const float3 p0 = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]);
         const float3 q1 = float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]), q2 = float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]);
         const float3 lp = p0 * w3.x + q1 * w3.y + q2 * w3.z;
         const float lod = b == 0 ? 0.0 : 3.0;
         const int wrapM = int(I.mat.wrapBump + 0.5) & 3;
         const MapX mx = mapX(I.mat);
         const float3 mb = mapBase(mx, uv, lp);
#define MAPT(slot) mapSample(maps[int(slot) - 1], mx, mb, n, float3(0.0), float3(0.0), lod)
         if (I.mat.mapAlbedo > 0.5) base *= mapLin(MAPT(I.mat.mapAlbedo).rgb);
         if (I.mat.mapRoughness > 0.5) rough = clamp(I.mat.roughness * MAPT(I.mat.mapRoughness).r, 0.045, 1.0);
         if (I.mat.mapMetallic > 0.5) metal = clamp(I.mat.metallic * MAPT(I.mat.mapMetallic).r, 0.0, 1.0);
         if (I.mat.mapEmission > 0.5) emMap = mapLin(MAPT(I.mat.mapEmission).rgb);
         if (I.mat.mapSheen > 0.5) shW *= MAPT(I.mat.mapSheen).r;
         if (I.mat.mapCoat > 0.5) ccW *= MAPT(I.mat.mapCoat).r;
         if (I.mat.mapTransmission > 0.5) transMap = MAPT(I.mat.mapTransmission).r;
         if (I.mat.mapSpecular > 0.5) specMap = MAPT(I.mat.mapSpecular).r;
         float alpha = 1.0 - I.mat.clear;
         if (I.mat.mapOpacity > 0.5) alpha *= MAPT(I.mat.mapOpacity).r;
#undef MAPT
#if FLD_MAT_ANY
         // Field material program (row 1.3): after the maps, before the cut; it replaces what it writes. Height is not
         // traced (no screen derivatives at a ray hit); the normal goes through the triangle's uv frame below.
         float3 fldNrm = float3(0.0, 0.0, 1.0);
         float2 fldDh = float2(0.0); float3 fldE1 = float3(0.0), fldE2 = float3(0.0);
         if (fldOn)
         {
            FldMat fo;
            fo.base = base; fo.roughness = rough; fo.metallic = metal; fo.normal = float3(0.0, 0.0, 1.0); fo.height = 0.0;
            fo.emission = float3(I.mat.emission) * emMap; fo.opacity = alpha; fo.mask = 1.0;
            fo.prm0 = float4(I.mat.p0, I.mat.p1, I.mat.p2, I.mat.p3); fo.prm1 = float4(I.mat.p4, I.mat.p5, I.mat.p6, I.mat.p7); fo.prm2 = float4(I.mat.p8, I.mat.p9, I.mat.p10, I.mat.p11); fo.prm3 = float4(I.mat.p12, I.mat.p13, I.mat.p14, I.mat.p15);
            float3 fldW = float3(0.0);
            if (I.wr != 0)
            {
               const device float* wp2 = reinterpret_cast<const device float*>(I.wr);
               fldW = float3(wp2[ix.x * 3], wp2[ix.x * 3 + 1], wp2[ix.x * 3 + 2]) * w3.x + float3(wp2[ix.y * 3], wp2[ix.y * 3 + 1], wp2[ix.y * 3 + 2]) * w3.y + float3(wp2[ix.z * 3], wp2[ix.z * 3 + 1], wp2[ix.z * 3 + 2]) * w3.z;
            }
            const float4 fldG = float4(backHit ? 1.0 : 0.0, I.mat.objRand, fldW.x, fldW.y);
            const float4 fldA = float4(fldW.z, 0.0, 0.0, 0.0);
            const float4 fldI = float4(I.mat.fimg0, I.mat.fimg1, I.mat.fimg2, I.mat.fimg3);
            fldMatDispatch(int(abs(I.mat.program) + 0.5), fo, lp, n, uv, f.fld.x, p, -d, fldG, fldA, maps, fldI, lod);
            if (b == 0 && !hairM && fldMatHasHeight(int(abs(I.mat.program) + 0.5)))
            {
               // Row 2.6 bump: no screen derivatives at a ray hit, so the height is read twice more, a step along
               // each triangle edge (about a pixel wide at this distance); the two differences are the gradient.
               const float3 le1 = q1 - p0, le2 = q2 - p0;
               const float3 we1 = (I.normalM * float4(le1, 0.0)).xyz, we2 = (I.normalM * float4(le2, 0.0)).xyz;
               const float stp = max(h.distance, 1e-3) * 1e-3;
               const float k1 = stp / max(length(we1), 1e-12), k2 = stp / max(length(we2), 1e-12);
               FldMat fa = fo, fb = fo;
               fldMatDispatch(int(abs(I.mat.program) + 0.5), fa, lp + le1 * k1, n, uv + (t1 - t0) * k1, f.fld.x, p + we1 * k1, -d, fldG, fldA, maps, fldI, lod);
               fldMatDispatch(int(abs(I.mat.program) + 0.5), fb, lp + le2 * k2, n, uv + (t2 - t0) * k2, f.fld.x, p + we2 * k2, -d, fldG, fldA, maps, fldI, lod);
               fldDh = float2(fa.height - fo.height, fb.height - fo.height);
               fldE1 = we1 * k1; fldE2 = we2 * k2;
            }
            base = fo.base; rough = clamp(fo.roughness, 0.045, 1.0); metal = clamp(fo.metallic, 0.0, 1.0);
            fldEm = fo.emission; fldEmSet = true; alpha = fo.mask < 0.5 ? 0.0 : fo.opacity; fldNrm = fo.normal;
         }
#endif
                  if (!cutBy(I) && alpha < 1.0 && skips < 16 && alpha < (I.mat.alphaCutoff > 0.0 ? I.mat.alphaCutoff : rnd(qs)))
         {
            // Cut out or not covered: the ray goes on through, the same bounce.
            skips++; if (b == 0) cov = 0.0;
            // By the shadow ray's step: the smallest one left a ray that grazes a card on it, met it again 16 times and drew it solid.
            o = p + d * max(f.shQ.w, 1e-3); b--; alive = true; continue;
         }
         if (lcAsk && lcCut && lcCell > 0.0)
         {
            float3 v;
            if (lcRead(lc, p, lcN, float3(rnd(seed), rnd(seed), rnd(seed)) - 0.5, lcCell, lcLv, recOf(inst, h), seed, v)) { L += T * v; break; }
         }
         if (I.mat.mapNormal > 0.5 && !hairM)
         {
            const float3 e1 = q1 - p0, e2 = q2 - p0;
            const float2 mu0 = mapUv(mx, mapBase(mx, t0, p0), n), mu1 = mapUv(mx, mapBase(mx, t1, q1), n), mu2 = mapUv(mx, mapBase(mx, t2, q2), n);
            const float2 d1 = mu1 - mu0, d2 = mu2 - mu0;
            const float det = d1.x * d2.y - d2.x * d1.y;
            if (abs(det) > 1e-12)
            {
               float3 tg = normalize((I.normalM * float4((e1 * d2.y - e2 * d1.y) / det, 0.0)).xyz);
               const float3 bg = (I.normalM * float4((e2 * d1.x - e1 * d2.x) / det, 0.0)).xyz;
               tg = normalize(tg - n * dot(n, tg));
               float3 bt = cross(n, tg);
               if (dot(bt, bg) < 0.0) bt = -bt;
               if (backHit) { tg = -tg; bt = -bt; } // the flipped side mirrors the frame, as the raster's cotangent frame does
               const float3 s = mapNormalTS(maps[int(I.mat.mapNormal) - 1], mx, (int(I.mat.wrapBump + 0.5) & 4) != 0, I.mat.normalStrength, mapUv(mx, mb, n),
                                            float2(0.0), float2(0.0), lod, I.mat.detailScale, I.mat.detailStrength);
               n = normalize(tg * s.x + bt * s.y + n * s.z);
            }
         }
#if FLD_MAT_ANY
         if (fldOn && !hairM && any(fldNrm != float3(0.0, 0.0, 1.0)))
         {
            // The program's tangent-space normal in the triangle's mesh-uv frame (as the normal map's, unmapped uv).
            const float3 e1 = q1 - p0, e2 = q2 - p0;
            const float2 d1 = t1 - t0, d2 = t2 - t0;
            const float det = d1.x * d2.y - d2.x * d1.y;
            if (abs(det) > 1e-12)
            {
               float3 tg = normalize((I.normalM * float4((e1 * d2.y - e2 * d1.y) / det, 0.0)).xyz);
               const float3 bg = (I.normalM * float4((e2 * d1.x - e1 * d2.x) / det, 0.0)).xyz;
               tg = normalize(tg - n * dot(n, tg));
               float3 bt = cross(n, tg);
               if (dot(bt, bg) < 0.0) bt = -bt;
               if (backHit) { tg = -tg; bt = -bt; }
               n = normalize(tg * fldNrm.x + bt * fldNrm.y + n * fldNrm.z);
            }
         }
         if (any(fldDh != float2(0.0)))
         {
            // The same surface gradient as the raster: n' = |det| n - sign(det) (dh1 r1 + dh2 r2).
            const float3 r1 = cross(fldE2, n), r2 = cross(n, fldE1);
            const float det = dot(fldE1, r1);
            const float3 nb = abs(det) * n - sign(det) * (fldDh.x * r1 + fldDh.y * r2);
            if (dot(nb, nb) > 1e-30) n = normalize(nb);
         }
#endif
      }
      // Rounded edges, then the micro-surface on top of them (Render3DMicro.h).
      cone += coneA * h.distance;
      if (I.mat.bevel > 0.0 && !hairM && b < 3)
      {
         const float3 bt = abs(ns.z) < 0.999 ? normalize(cross(ns, float3(0.0, 0.0, 1.0))) : float3(1.0, 0.0, 0.0), bb = cross(ns, bt);
         const uint me = recOf(inst, h);
         float3 sum = float3(0.0);
         for (int k = 0; k < 4; k++)
         {
            // Two probes along the face's own direction, one along each side.
            const float3 ax = k < 2 ? ns : (k == 2 ? bt : bb), au = k < 2 ? bt : (k == 2 ? bb : ns), av = cross(ax, au);
            const float2 dk = bevelDisk(rnd(seed), rnd(seed));
            const float hh = I.mat.bevel * sqrt(max(1.0 - dot(dk, dk), 0.0));
            float3 bo = p + I.mat.bevel * (au * dk.x + av * dk.y) + ax * hh; float left = 2.0 * hh;
            for (int s = 0; s < 4 && left > 0.0; s++)
            {
               ray br(bo, -ax, 0.0, left);
               const intersection_result<triangle_data, instancing> bh = it.intersect(br, rtArgs.tlas);
               if (bh.type != intersection_type::triangle) break;
               const float step = bh.distance + max(1e-6, I.mat.bevel * 1e-3);
               if (recOf(inst, bh) == me)
               {
                  const uint3 bx = uint3(ib[bh.primitive_id * 3], ib[bh.primitive_id * 3 + 1], ib[bh.primitive_id * 3 + 2]);
                  const float2 bw = bh.triangle_barycentric_coord;
                  const float3 bl = float3(vb[bx.x * 6 + 3], vb[bx.x * 6 + 4], vb[bx.x * 6 + 5]) * (1.0 - bw.x - bw.y)
                                  + float3(vb[bx.y * 6 + 3], vb[bx.y * 6 + 4], vb[bx.y * 6 + 5]) * bw.x
                                  + float3(vb[bx.z * 6 + 3], vb[bx.z * 6 + 4], vb[bx.z * 6 + 5]) * bw.y;
                  const float3 bn = normalize((I.normalM * float4(bl, 0.0)).xyz) * (backHit ? -1.0 : 1.0);
                  sum += bn * bevelWeight((bo - ax * bh.distance - p) / I.mat.bevel, bn, ns, bt, bb);
               }
               bo -= ax * step; left -= step;
            }
         }
         // The turn from the face's normal to the rounded one, on whatever normal the maps left.
         if (dot(sum, sum) > 1e-12) { const float3 nb = n + normalize(sum) - ns; if (dot(nb, nb) > 1e-6) n = normalize(nb); }
      }
      if (I.mat.microKind > 0.5 && !hairM)
      {
         const float3 lp = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]) * w3.x + float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]) * w3.y
                         + float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]) * w3.z;
         const float4 mc = microApply(n, rough, int(I.mat.microKind + 0.5), I.mat.microSize, I.mat.microStrength, I.normalM[0].xyz, I.normalM[1].xyz, I.normalM[2].xyz,
                                      lp, cone / sqrt(max(abs(dot(ns, d)), 0.05)), backHit ? -1.0 : 1.0);
         n = mc.xyz; rough = clamp(mc.w, 0.045, 1.0);
      }
      coneA += 0.25 * rough * rough; // the next hit is seen through this lobe: its grain is that much coarser
      if (b == 0) dist0 = h.distance;
      if (gOpen)
      {
         alb0 = gT * base; n0 = n;
         const float gl = clamp(I.mat.transmission, 0.0, 1.0);
         gOpen = !hairM && rough < 0.15 && ccW <= 0.0 && max(metal, gl) > 0.9;
         gT = alb0;
      }
#if FLD_MAT_ANY
      if (!fldEmSet) fldEm = float3(I.mat.emission) * emMap;
      if (any(fldEm > 0.0))
#else
      if (any(float3(I.mat.emission) > 0.0))
#endif
      {
         // Emission seen along the path. After a bounce, emitter sampling below could have found it too: power-heuristic MIS.
         float wE = 1.0;
         if (b > 0 && nEm > 0 && I.mat.emTri >= 0.0)
         {
            const EmTri t = ems[int(I.mat.emTri) + int(h.primitive_id)];
            const float3 gn = cross(t.e1.xyz, t.e2.xyz);
            const float cosL = abs(dot(gn, d)) / max(length(gn), 1e-12);
            const float pL = pEm * t.e1.w * h.distance * h.distance / max(cosL, 1e-6);
            wE = lastPdfB * lastPdfB / max(lastPdfB * lastPdfB + pL * pL, 1e-20);
         }
#if FLD_MAT_ANY
         const float3 eHit = T * fldEm * wE;
#else
         const float3 eHit = T * float3(I.mat.emission) * emMap * wE;
#endif
         if (b == 0) L0 += eHit; else L += eHit; // an emitter seen straight from the lens is never a firefly
      }
      const float3 V = -d; const float nDotV = max(dot(n, V), 1e-4);
      float3 shN = n; // row 5.1: the sheen lobe leans along the triangle's mesh-uv tangent
      if (shW > 0.0 && I.mat.sheenDir != 0.0 && I.uvb != 0)
      {
         const device float* uvs = reinterpret_cast<const device float*>(I.uvb);
         const float2 u0 = float2(uvs[ix.x * 2], uvs[ix.x * 2 + 1]);
         const float2 d1 = float2(uvs[ix.y * 2], uvs[ix.y * 2 + 1]) - u0, d2 = float2(uvs[ix.z * 2], uvs[ix.z * 2 + 1]) - u0;
         const float3 a0 = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]);
         const float3 e1 = float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]) - a0, e2 = float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]) - a0;
         const float det = d1.x * d2.y - d2.x * d1.y;
         if (abs(det) > 1e-12) shN = sheenTilt(n, (I.normalM * float4((e1 * d2.y - e2 * d1.y) / det, 0.0)).xyz, I.mat.sheenDir);
      }
      const float shNV = max(dot(shN, V), 1e-4);
      const float shMax = shW * maxc(float3(I.mat.sheenColor)), shV = shMax > 0.0 ? 1.0 - shMax * sheenE(shNV, I.mat.sheenRoughness) : 1.0;
      const float3 f0 = mix(float3(clamp((0.04 + I.mat.f0Extra) * specMap, 0.0, 1.0)) * float3(I.mat.specTint), base, metal);
      const uint mf = as_type<uint>(I.mat.matFlags);
      if ((mf & 1u) != 0u) // holdout: transparent alpha on primary ray, blocks GI on bounces
      {
         if (b == 0) { cov = 0.0; L = float3(0.0); L0 = float3(0.0); alb0 = float3(0.0); }
         break;
      }
      if ((mf & 2u) != 0u && b == 0) // shadow catcher: outputs shadow ratio matte on primary hit; bounces GI for b > 0
      {
         float3 ldsc = float3(0.0, 1.0, 0.0), Lesc = float3(0.0); float tmsc = 0.0, pLsc = -1.0; float2 ltsc = float2(1.0); int lixsc = -1;
         ptPickLight(f, LL, ems, nEm, pEm, int(f.fld.y + 0.5), p, n, qs, ldsc, Lesc, tmsc, pLsc, ltsc, I.mat.unlit, lixsc);
         const float nLsc = max(dot(n, ldsc), 0.0);
         float uLum = 0.0, sLum = 0.0;
         if (nLsc > 1e-5 && dot(ns, ldsc) > 0.0 && any(Lesc > 0.0))
         {
            const float3 uLe = Lesc * fogTr(u, p, ldsc, tmsc);
            float3 sLe = uLe;
            if (pLsc > -1.5 && occludedAlpha(rtArgs.tlas, inst, maps, offRay(p, ns), ldsc, tmsc, f.shQ.w, seed, lixsc))
               sLe *= (pLsc > 0.0 ? 0.0 : 1.0 - f.shP.w);
            uLum = dot(uLe * nLsc * ltsc.x, float3(0.2126, 0.7152, 0.0722));
            sLum = dot(sLe * nLsc * ltsc.x, float3(0.2126, 0.7152, 0.0722));
         }
         cov = uLum > 1e-5 ? clamp(1.0 - sLum / uLum, 0.0, 1.0) : 0.0;
         L = float3(0.0); L0 = float3(0.0); alb0 = float3(1.0);
         break;
      }
      const bool useAniso = !hairM && abs(I.mat.anisotropy) > 0.001;
      float3 anT = float3(1.0, 0.0, 0.0), anB = float3(0.0, 1.0, 0.0);
      float anAx = 0.0, anAy = 0.0;
      if (useAniso)
      {
         anT = abs(n.z) < 0.999 ? normalize(cross(n, float3(0.0, 0.0, 1.0))) : normalize(cross(n, float3(1.0, 0.0, 0.0)));
         if (I.uvb != 0)
         {
            const device float* uvs = reinterpret_cast<const device float*>(I.uvb);
            const float2 u0 = float2(uvs[ix.x * 2], uvs[ix.x * 2 + 1]);
            const float2 d1 = float2(uvs[ix.y * 2], uvs[ix.y * 2 + 1]) - u0, d2 = float2(uvs[ix.z * 2], uvs[ix.z * 2 + 1]) - u0;
            const float3 a0 = float3(vb[ix.x * 6], vb[ix.x * 6 + 1], vb[ix.x * 6 + 2]);
            const float3 e1 = float3(vb[ix.y * 6], vb[ix.y * 6 + 1], vb[ix.y * 6 + 2]) - a0, e2 = float3(vb[ix.z * 6], vb[ix.z * 6 + 1], vb[ix.z * 6 + 2]) - a0;
            const float det = d1.x * d2.y - d2.x * d1.y;
            if (abs(det) > 1e-12) { const float3 rawT = (I.normalM * float4((e1 * d2.y - e2 * d1.y) / det, 0.0)).xyz; if (dot(rawT, rawT) > 1e-12) anT = normalize(rawT - n * dot(rawT, n)); }
         }
         anB = normalize(cross(n, anT));
         if (backHit) { anT = -anT; anB = -anB; }
         anisoRotate(n, anT, anB, I.mat.anisoRot);
         anisoAlphas(rough, I.mat.anisotropy, anAx, anAy);
      }
      const float3 msK = ptMs(f0, rough, nDotV, eLut) * iridGain(I.mat.iridescence, I.mat.iridIor, I.mat.iridThickness, nDotV, f0);
      // Subsurface and translucency (C9) take the diffuse share by chance: mode 1 walks the volume, mode 2 passes the
      // diffuse to the far side; otherwise the plain diffuse.
      int dm = 0;
      if (!hairM && metal < 1.0 && (I.mat.subsurface > 0.0 || I.mat.translucency > 0.0))
      {
         const float tlW = clamp(I.mat.translucency, 0.0, 1.0), ssW = clamp(I.mat.subsurface, 0.0, 1.0) * (1.0 - tlW);
         const float um = rnd(qs);
         dm = um < tlW ? 2 : (um < tlW + ssW && max(float3(I.mat.sssRadius).x, max(float3(I.mat.sssRadius).y, float3(I.mat.sssRadius).z)) > 1e-4 ? 1 : 0);
      }
      const float glW = hairM ? 0.0 : clamp(I.mat.transmission * transMap, 0.0, 1.0) * (1.0 - metal);
      if (glW > 0.0 && rnd(qs) < glW)
      {
         // Glass by its share, as the GL tracer: a GGX microfacet, then reflect or refract by the exact Fresnel; the
         // weight is Walter et al. 2007's for a microfacet drawn from D * nDotH. Transmission takes the base colour.
         const float tRough = I.mat.transRough > 0.0 ? clamp(I.mat.transRough, 0.0, 1.0) : rough;
         const float ta = max(0.002, tRough * tRough);
         const float3 Hm = ggxSampleH(n, ta, rnd(qs), rnd(qs));
         const float cosI = dot(V, Hm);
         if (cosI <= 1e-5) break;
         float ior = max(I.mat.ior, 1.0001);
         if (I.mat.dispersion > 0.0 && b == 0)
         {
            const int ch = min(int(rnd(qs) * 3.0), 2);
            const float shift = (ch == 0 ? -0.04 : (ch == 2 ? 0.04 : 0.0)) * I.mat.dispersion;
            ior = max(ior + shift, 1.0001);
            T *= ch == 0 ? float3(3.0, 0.0, 0.0) : (ch == 1 ? float3(0.0, 3.0, 0.0) : float3(0.0, 0.0, 3.0));
         }
         const float eta = backHit ? ior : 1.0 / ior;
         float3 nd; bool thru = false;
         if (rnd(qs) < ptFd(cosI, eta)) { nd = reflect(d, Hm); if (dot(ns, nd) <= 0.0) break; }
         else
         {
            nd = refract(d, Hm, eta);
            if (dot(nd, nd) < 1e-6 || dot(ns, nd) >= 0.0) break;
            // Beer-Lambert volume absorption on exit through the dielectric (thickness = h.distance).
            if (backHit) T *= exp(-(-log(max(base, float3(1e-4)))) * h.distance);
            thru = true;
         }
         const float gV = max(abs(dot(n, V)), 1e-4), gL = max(abs(dot(n, nd)), 1e-4), gH = max(dot(n, Hm), 1e-4);
         T *= min(cosI * ptG1(gV, ta) * ptG1(gL, ta) / (gV * gH), 4.0);
         lastPdfB = 1e8; skyK = float3(1.0); rk = thru ? 16u : 8u; // a sharp lobe: an emitter it finds counts in full
         if (b >= 2)
         {
            const float q = clamp(max(T.x, max(T.y, T.z)), 0.05, 0.95);
            if (rnd(qs) > q) break;
            T /= q;
         }
         o = offRay(p, thru ? -ns : ns); d = normalize(nd);
         { alive = true; continue; }
      }
      if (lcCell > 0.0 && lcRec < 0 && !any(float3(I.mat.emission) > 0.0) && rough > 0.2 && min(T.x, min(T.y, T.z)) > 1e-5)
      {
         lcRec = lcOpen(lc, p, lcN, lcCell, lcLv, recOf(inst, h));
         lcT = T; lcL = L;
      }
      if (u.em.w > 0.0 && metal < 1.0 && !hairM)
      {
         // Row 4.4: caustics, the photons' irradiance here (read through a jittered cell, a box blur over the passes).
         const float3 Ec = causGet(caus, causKey(p, ns, u.em.w, float2(rnd(qs), rnd(qs)) - 0.5));
         if (any(Ec > 0.0)) L += T * (float3(1.0) - ptF(nDotV, f0)) * (1.0 - metal) * base * (1.0 / 3.14159265) * Ec;
      }
      if (b == 0) L += base * pow(1.0 - nDotV, 3.0) * f.eye.w; // Render 3D's rim, as the raster, so settling keeps the look
      for (int i = 0; i < int(f.fld.y + 0.5); i++) // ambient lights: the raster's flat, unshadowed fill, so settling keeps it
         if (int(LL[i].vec.w) == 3 && !unlitBy(I.mat.unlit, i)) L += T * base * (1.0 - metal) * LL[i].color.xyz * LL[i].terms.x;
      // direct light, the same model as the raster
      const int count = int(f.fld.y + 0.5);
      // next-event estimation: an emissive triangle (chance pEm, picked by power) or one light, picked uniformly and
      // weighted by the count and the chance of taking this branch (unbiased). Both branches only set up the sample;
      // one shadow ray and one BSDF evaluation below serve either (keeps the kernel small).
      float3 ld = float3(0.0, 1.0, 0.0), Le = float3(0.0); float tmax = 0.0, pL = -1.0; float2 lterms = float2(1.0); int lix = -1;
      ptPickLight(f, LL, ems, nEm, pEm, count, p, hairM || dm == 2 ? float3(0.0) : n, qs, ld, Le, tmax, pL, lterms, I.mat.unlit, lix, V,
                  float4(max(0.002, rough * rough), (1.0 - metal) * maxc(base) + 1e-3, maxc(f0), nDotV));
      // Hair: one place across the fibre per hit (the paper's integral over h), the same for the light and the bounce.
      const float hH = hairM ? rnd(qs) * 2.0 - 1.0 : 0.0;
      const float hBm = clamp(I.mat.roughness, 0.02, 1.0), hBn = -I.mat.hairRadialNeg;
      if ((hairM || (dot(n, ld) > 1e-5 && dot(ns, ld) > 0.0) || (dm == 2 && dot(n, ld) < -1e-5 && dot(ns, ld) < 0.0)) && any(Le > 0.0))
      {
         // Lights keep the live picture's shadow strength, so settling does not darken shadows the user already sees;
         // emitters are surfaces, fully blocked.
         float pB = 0.0;
         float3 fe = hairM ? hairBsdf(V, ld, hT, float3(I.mat.hairSigma), hBm, hBn, I.mat.hairShift, I.mat.ior, hH, pB) * lterms.x
                  : dm == 2 ? ptEvalT(n, V, ld, base, metal, rough, f0, lterms, msK, pB)
                  : useAniso ? ptEvalAniso(n, anT, anB, V, ld, base, metal, anAx, anAy, f0, dm == 1 ? float2(0.0, lterms.y) : lterms, msK, pB, I.mat.diffuseRough)
                           : ptEval(n, V, ld, base, metal, rough, f0, dm == 1 ? float2(0.0, lterms.y) : lterms, msK, pB, I.mat.diffuseRough);
         if (shW > 0.0 || ccW > 0.0)
         {
            // Sheen and clearcoat (with coatIor & coatTint) on the light sample; bounces see the base BSDF.
            const float nL = max(dot(n, ld), 0.0), nH = max(dot(n, normalize(V + ld)), 0.0), vH = max(dot(V, normalize(V + ld)), 0.0);
            const float ccF0 = coatF0(I.mat.coatIor > 0.5 ? I.mat.coatIor : 1.5);
            const float cF = ccF0 + (1.0 - ccF0) * pow(1.0 - nDotV, 5.0);
            fe *= mix(float3(1.0), float3(I.mat.coatTint), ccW) * (1.0 - ccW * cF);
            if (shW > 0.0)
               fe = fe * shV
                  + float3(I.mat.sheenColor) * (I.mat.sheenDir != 0.0 ? sheenLtc(max(dot(shN, ld), 0.0), shNV, dot(ld, V), I.mat.sheenRoughness) * max(dot(shN, ld), 0.0) : sheenLtc(nL, nDotV, dot(ld, V), I.mat.sheenRoughness) * nL) * shW * lterms.y;
            if (ccW > 0.0) fe += ccW * coatSpec(nH, nDotV, max(nL, 1e-4), vH, clamp(I.mat.coatRoughness, 0.02, 1.0), ccF0) * nL * lterms.y;
         }
         shOffer(sh, offRay(p, dot(ns, ld) < 0.0 ? -ns : ns), ld, tmax, T * fe * Le * (pL > 0.0 ? pL / max(pL * pL + pB * pB, 1e-20) : 1.0), // emitters: power-heuristic MIS
                 pL > 0.0 ? 0.0 : pL > -1.5 ? 1.0 - f.shP.w : 1.0, lix, seed);
      }
      // The HDRI as a light: one direction drawn in proportion to the sky's light, weighted against the bounce
      // (power heuristic), so a small bright sun is found at every hit instead of by a lucky bounce. The sample
      // carries what the bounce would: sheen, the coat's share, and the lobe's sky scale (skyK).
      if (!hairM && dm != 1 && u.em.z > 0.5)
      {
         envMis = 1.0;
         float pE = 0.0;
         // Four places in the sky, one kept by the light it would bring here (as ptPickLight): half a sky is below
         // any wall's horizon, and a sample spent there taught nothing.
         float3 ed = float3(0.0, 1.0, 0.0); float eW = 0.0, eP = 0.0;
         {
            const float a1 = rnd(qs), a2 = rnd(qs); float x = rnd(qs);
            const int mS = 4;
            for (int k = 0; k < mS; k++)
            {
               float pk = 0.0;
               const float3 dk = envPick(f, ecdf, float2(fract(a1 + float(k) * 0.618034), (a2 + float(k)) / float(mS)), pk);
               const float cs = dm == 2 ? abs(dot(n, dk)) : max(dot(n, dk), 0.0);
               if (!(pk > 0.0 && cs > 1e-5)) continue;
               const float want = maxc(sampleEnv(f, et, dk, 0.0)) * cs + 1e-8, w = want / (pk * float(mS));
               eW += w; const float q = w / eW;
               if (x < q) { x /= q; ed = dk; pE = pk; eP = want; }
               else x = (x - q) / max(1.0 - q, 1e-6);
            }
         }
         const float eK = eP > 0.0 ? eW * pE / eP : 0.0; // the choice's weight; 1 for a lone candidate
         const float eL = dot(n, ed);
         const bool under = dm == 2 && eL < 0.0;
         if (pE > 0.0 && abs(eL) > 1e-5 && (dot(ns, ed) > 0.0) != under)
         {
            float pB = 0.0;
            float3 fe = dm == 2 ? ptEvalT(n, V, ed, base, metal, rough, f0, float2(1.0), msK, pB)
                      : useAniso ? ptEvalAniso(n, anT, anB, V, ed, base, metal, anAx, anAy, f0, float2(1.0), msK, pB, I.mat.diffuseRough)
                                 : ptEval(n, V, ed, base, metal, rough, f0, float2(1.0), msK, pB, I.mat.diffuseRough);
            const float nLe = max(eL, 0.0);
            if (shW > 0.0) fe = fe * shV + float3(I.mat.sheenColor) * (I.mat.sheenDir != 0.0 ? sheenLtc(max(dot(shN, ed), 0.0), shNV, dot(ed, V), I.mat.sheenRoughness) * max(dot(shN, ed), 0.0) : sheenLtc(nLe, nDotV, dot(ed, V), I.mat.sheenRoughness) * nLe) * shW;
            fe *= mix(float3(1.0), f.ambient.xyz * 3.0, clamp((1.0 - ptProbs(f0, metal, nDotV).x) * abs(eL) / 3.14159265 / max(pB, 1e-6), 0.0, 1.0));
            float pBm = pB;
            if (ccW > 0.0)
            {
               const float cR = clamp(I.mat.coatRoughness, 0.02, 1.0), cP = clamp(ccW * (0.04 + 0.96 * pow(1.0 - nDotV, 5.0)), 0.0, 0.95);
               const float3 hc = normalize(V + ed);
               const float cnH = max(dot(n, hc), 0.0), cvH = max(dot(V, hc), 1e-4);
               fe = fe * (1.0 - cP) + (eL > 0.0 ? float3(ccW * coatSpec(cnH, nDotV, max(eL, 1e-4), cvH, cR) * eL) : float3(0.0));
               pBm = cP * (eL > 0.0 ? distGGX(cnH, cR) * cnH / (4.0 * cvH) : 0.0) + (1.0 - cP) * pB;
            }
            if (any(fe > 0.0))
               shOffer(sh, offRay(p, dot(ns, ed) < 0.0 ? -ns : ns), ed, 1e4, T * fe * sampleEnv(f, et, ed, 0.0) * (eK * pE / max(pE * pE + pBm * pBm, 1e-20)), 0.0, -1, seed);
         }
      }
      if (hairM)
      {
         const float3 nd = hairSample(V, hT, float3(I.mat.hairSigma), hBm, hBn, I.mat.hairShift, I.mat.ior, hH, float4(rnd(qs), rnd(qs), rnd(qs), rnd(qs)));
         float pdH = 0.0;
         const float3 fH = hairBsdf(V, nd, hT, float3(I.mat.hairSigma), hBm, hBn, I.mat.hairShift, I.mat.ior, hH, pdH);
         if (pdH <= 1e-6) break;
         T *= min(fH / pdH, float3(4.0));
         lastPdfB = pdH; skyK = float3(1.0); rk = 8u;
         if (b >= 2)
         {
            const float q = clamp(max(T.x, max(T.y, T.z)), 0.05, 0.95);
            if (rnd(qs) > q) break;
            T /= q;
         }
         o = offRay(p, dot(ns, nd) < 0.0 ? -ns : ns); d = nd;
         { alive = true; continue; }
      }
      if (dm == 1)
      {
         const float2 lq = ptProbs(f0, metal, nDotV);
         if (rnd(qs) < lq.x)
         {
            // The specular lobe on its own (the walk takes the diffuse share).
            const float3 nd = reflect(d, ggxSampleH(n, max(0.002, rough * rough), rnd(qs), rnd(qs)));
            float pd = 0.0;
            const float3 fs = ptEval(n, V, nd, base, metal, rough, f0, float2(0.0, 1.0), msK, pd);
            const float ps = pd - lq.y * max(dot(n, nd), 0.0) / 3.14159265;
            if (ps <= 1e-6 || dot(ns, nd) <= 0.0) break;
            T *= fs / ps; lastPdfB = pd; skyK = float3(1.0); rk = 8u;
            o = offRay(p, ns); d = nd;
         }
         else
         {
            // Random walk: in through a cosine below the surface, free flights of mean free path ss.xyz (one channel
            // drawn per step, weighted by the mixture of the three pdfs), isotropic scattering at a single-scatter albedo
            // inverted from the base colour (so the walk's total albedo is close to it), out where a flight meets a
            // surface. There the light leaves as a white Lambert surface (the colour is in the throughput).
            const float3 Fv = ptF(nDotV, f0);
            float3 Tw = (float3(1.0) - Fv) * (1.0 - metal) / max(lq.y, 1e-3);
            const float3 sg = 1.0 / max(float3(I.mat.sssRadius) * SSS_D, float3(1e-4));
            const float3 A = clamp(base, 0.0, 0.999);
            const float3 qa = 4.09712 + 4.20863 * A - sqrt(9.59217 + 41.6808 * A + 17.7126 * A * A);
            const float3 alb = 1.0 - qa * qa;
            // Entry as Cycles' Random Walk (subsurface_entry_bounce): the incoming ray refracted at the IOR through a
            // GGX microfacet of alpha = roughness^2, not a cosine; a draw that would leave the surface ends the path.
            float3 wd;
            {
               const float3 Hm = ggxSampleH(ns, max(0.002, rough * rough), rnd(qs), rnd(qs));
               const float ci = dot(V, Hm), ne = 1.0 / clamp(I.mat.ior, 1.01, 3.8);
               wd = ci > 0.0 ? -ne * V + (ne * ci - sqrt(max(1.0 - ne * ne * (1.0 - ci * ci), 1e-14))) * Hm : ns;
               if (dot(ns, wd) >= 0.0) break;
            }
            float3 wp = offRay(p, -ns);
            bool out = false; float3 q = p, no = ns;
            for (int s = 0; s < 256 && !out; s++)
            {
               // The channel is drawn in proportion to the walk's throughput so far, so a channel that has kept its
               // weight (the long red path in skin) is not starved by draws from the short ones.
               const float3 cw = max(Tw, float3(1e-6)) / max(Tw.x + Tw.y + Tw.z, 3e-6);
               const float u0 = rnd(qs);
               const float sc = u0 < cw.x ? sg.x : (u0 < cw.x + cw.y ? sg.y : sg.z);
               const float tt = -log(max(1.0 - rnd(qs), 1e-7)) / sc;
               ray wr(wp, wd, 0.0, tt);
               intersection_result<triangle_data, instancing> wh = it.intersect(wr, rtArgs.tlas);
               if (wh.type == intersection_type::triangle)
               {
                  const float3 tr = exp(-sg * wh.distance);
                  Tw *= tr / max(dot(cw, tr), 1e-20);
                  q = wp + wd * wh.distance;
                  constant RInst& J = inst[recOf(inst, wh)];
                  const device uint* jb = reinterpret_cast<const device uint*>(J.ib);
                  const device float* jv = reinterpret_cast<const device float*>(J.vb);
                  const uint3 jx = uint3(jb[wh.primitive_id * 3], jb[wh.primitive_id * 3 + 1], jb[wh.primitive_id * 3 + 2]);
                  const float2 jc = wh.triangle_barycentric_coord;
                  const float3 jw = float3(1.0 - jc.x - jc.y, jc.x, jc.y);
                  const float3 jn = float3(jv[jx.x * 6 + 3], jv[jx.x * 6 + 4], jv[jx.x * 6 + 5]) * jw.x
                                  + float3(jv[jx.y * 6 + 3], jv[jx.y * 6 + 4], jv[jx.y * 6 + 5]) * jw.y
                                  + float3(jv[jx.z * 6 + 3], jv[jx.z * 6 + 4], jv[jx.z * 6 + 5]) * jw.z;
                  const float3 gn = normalize((J.normalM * float4(jn, 0.0)).xyz);
                  no = dot(gn, wd) > 0.0 ? gn : -gn;
                  out = true;
               }
               else
               {
                  const float3 tr = exp(-sg * tt);
                  Tw *= alb * sg * tr / max(dot(cw, sg * tr), 1e-20);
                  wp += wd * tt;
                  const float cz = 1.0 - 2.0 * rnd(qs), ph = 6.28318530718 * rnd(qs), sz = sqrt(max(1.0 - cz * cz, 0.0));
                  wd = float3(sz * cos(ph), sz * sin(ph), cz);
                  const float left = maxc(Tw);
                  if (s >= 7 && left < 0.5) // a long walk that carries little ends by chance (unbiased): its group stops waiting
                  {
                     const float keep = max(left * 2.0, 0.1);
                     if (rnd(seed) > keep) break;
                     Tw /= keep;
                  }
               }
            }
            if (!out) break;
            T *= min(Tw, float3(8.0));
            float3 eld = float3(0.0, 1.0, 0.0), eLe = float3(0.0); float etm = 0.0, epL = -1.0; float2 elt = float2(1.0); int elix = -1;
            ptPickLight(f, LL, ems, nEm, pEm, count, q, no, qs, eld, eLe, etm, epL, elt, I.mat.unlit, elix);
            const float ec = dot(no, eld);
            if (ec > 1e-5 && any(eLe > 0.0))
            {
               const float epB = ec / 3.14159265;
               shOffer(sh, offRay(q, no), eld, etm, T * (epB * elt.x) * eLe * (epL > 0.0 ? epL / max(epL * epL + epB * epB, 1e-20) : 1.0), epL > 0.0 ? 0.0 : epL > -1.5 ? 1.0 - f.shP.w : 1.0, elix, seed);
            }
            d = cosineDir(no, rnd(qs), rnd(qs)); o = offRay(q, no);
            lastPdfB = max(dot(no, d), 1e-4) / 3.14159265; skyK = f.ambient.xyz * 3.0; rk = 4u; gath = true;
         }
         if (b >= 2)
         {
            const float q = clamp(max(T.x, max(T.y, T.z)), 0.05, 0.95);
            if (rnd(qs) > q) break;
            T /= q;
         }
         { alive = true; continue; }
      }
      // next direction: one lobe picked by Render 3D's lobe weights, weighted by the full BSDF over the mixture pdf
      const float2 lp = ptProbs(f0, metal, nDotV);
      const float a = max(0.002, rough * rough);
      // The clearcoat is a layer on top: it takes the bounce with its Fresnel share (pC), the base the rest; the
      // base's (1 - pC) attenuation and that choice cancel, so the base branch weighs as before.
      const float ccR = clamp(I.mat.coatRoughness, 0.02, 1.0);
      const float pC = ccW > 0.0 ? clamp(ccW * (0.04 + 0.96 * pow(1.0 - nDotV, 5.0)), 0.0, 0.95) : 0.0;
      const bool coatB = pC > 0.0 && rnd(qs) < pC;
      float3 nd; rk = 8u;
      if (coatB) { nd = reflect(d, ggxSampleH(n, ccR * ccR, rnd(qs), rnd(qs))); skyK = float3(1.0); }
      else if (rnd(qs) < lp.x) { nd = reflect(d, useAniso ? ggxSampleHVndfAniso(n, anT, anB, V, anAx, anAy, rnd(qs), rnd(qs)) : ggxSampleH(n, a, rnd(qs), rnd(qs))); skyK = float3(1.0); }
      else { nd = cosineDir(dm == 2 ? -n : n, rnd(qs), rnd(qs)); skyK = f.ambient.xyz * 3.0; gath = true; rk = 4u; }
      float pdfB = 0.0;
      float3 fB = dm == 2 ? ptEvalT(n, V, nd, base, metal, rough, f0, float2(1.0), msK, pdfB)
                : useAniso ? ptEvalAniso(n, anT, anB, V, nd, base, metal, anAx, anAy, f0, float2(1.0), msK, pdfB, I.mat.diffuseRough)
                           : ptEval(n, V, nd, base, metal, rough, f0, float2(1.0), msK, pdfB, I.mat.diffuseRough);
      float pdfC = 0.0;
      const float cnL = dot(n, nd);
      if (pC > 0.0 && cnL > 0.0)
      {
         const float3 hc = normalize(V + nd);
         const float cnH = max(dot(n, hc), 0.0), cvH = max(dot(V, hc), 1e-4);
         pdfC = distGGX(cnH, ccR) * cnH / (4.0 * cvH);
      }
      if (coatB)
      {
         if (pdfC <= 1e-6 || dot(ns, nd) <= 0.0) break;
         const float3 hc = normalize(V + nd);
         const float cw = ccW * coatSpec(max(dot(n, hc), 0.0), nDotV, max(cnL, 1e-4), max(dot(V, hc), 1e-4), ccR) * cnL / (pC * pdfC);
         T *= min(cw, 4.0);
         lastPdfB = pC * pdfC + (1.0 - pC) * pdfB;
      }
      else
      {
         if (pdfB <= 1e-6 || (dot(ns, nd) <= 0.0) != (dm == 2 && dot(n, nd) < 0.0)) break; // a mapped normal can send the bounce under the surface
         if (shW > 0.0) // the bounce sees the sheen too (the cosine half of the mixture covers its wide lobe)
         {
            const float nL = max(dot(n, nd), 0.0);
            fB = fB * shV
               + float3(I.mat.sheenColor) * (I.mat.sheenDir != 0.0 ? sheenLtc(max(dot(shN, nd), 0.0), shNV, dot(nd, V), I.mat.sheenRoughness) * max(dot(shN, nd), 0.0) : sheenLtc(nL, nDotV, dot(nd, V), I.mat.sheenRoughness) * nL) * shW;
         }
         T *= fB / pdfB;
         lastPdfB = pC * pdfC + (1.0 - pC) * pdfB;
      }
      if (b >= 2)
      {
         const float q = clamp(max(T.x, max(T.y, T.z)), 0.05, 0.95);
         if (rnd(qs) > q) break;
         T /= q;
      }
      o = offRay(p, dot(ns, nd) < 0.0 ? -ns : ns); d = nd;
      alive = true;
      } while (false);
      if (sh.w > 0.0)
      {
         float vis = 1.0;
         if (sh.keep < 1.0 && occludedAlpha(rtArgs.tlas, inst, maps, sh.o, sh.d, sh.tmax, f.shQ.w, seed, sh.li)) vis = sh.keep;
         if (vis > 0.0) L += sh.C * (vis * sh.w / max(max(sh.C.x, max(sh.C.y, sh.C.z)), 1e-20)) * fogTr(u, sh.o, sh.d, sh.tmax);
      }
      if (!alive) break;
   }
   if (lcRec >= 0)
   {
      const float3 v = clamp((L - lcL) / lcT, 0.0, 30.0) * kLcScale + float3(rnd(seed), rnd(seed), rnd(seed));
      atomic_fetch_add_explicit(&lc[lcRec + 2], uint(v.x), memory_order_relaxed);
      atomic_fetch_add_explicit(&lc[lcRec + 3], uint(v.y), memory_order_relaxed);
      atomic_fetch_add_explicit(&lc[lcRec + 4], uint(v.z), memory_order_relaxed);
      atomic_fetch_add_explicit(&lc[lcRec + 1], 1u, memory_order_relaxed);
   }
   L = (min(L, float3(30.0)) + L0) * chan; // firefly guard; chan weights a chromatic-aberration sample's one channel
   const bool add = u.info.x > 0.5;
   const float lum = dot(L, float3(0.2126, 0.7152, 0.0722));
   PtOut out;
   out.acc = (add ? prev.read(px) : float4(0.0)) + float4(L, cov);
   out.aux = (add ? prevAux.read(px) : float4(0.0)) + float4(alb0 * cov, cov > 0.0 ? lum * lum / cov : 0.0); // over cov: a part-covered pixel's light is judged at full cover
   out.gd = (add ? prevGd.read(px) : float4(0.0)) + float4(n0 * cov, dist0 * cov);
   oAcc.write(out.acc, px); oAux.write(out.aux, px); oGd.write(out.gd, px);
}
struct PtResU { float4 p; float4 clear; }; // p: sample count, tonemap, exposure
fragment float4 ptres_fs(SkyOut in [[stage_in]], constant PtResU& u [[buffer(0)]], texture2d<float> acc [[texture(0)]],
                         texture2d<float> aux [[texture(1)]], texture2d<float> dn [[texture(2)]], texture2d<float> gd [[texture(3)]])
{
   const uint2 px = uint2(in.pos.xy);
   const float4 a = acc.read(px);
   const float cov = a.a / u.p.x;
   float3 col = a.rgb / max(a.a, 1e-4); // mean radiance of the samples that hit
   if (u.p.w > 1.5) { if (a.a > 0.0) col = max(dn.read(px).rgb, float3(0.0)); } // PathTraceClean: the finished colour
   else if (u.p.w > 0.5 && gd.read(px).w > 0.0) // denoised lighting times the first-hit albedo (dn_prep_k's split)
      col = dn.read(px).rgb * max(aux.read(px).rgb / max(a.a, 1.0), float3(0.001));
   col *= u.p.z;
   // Blend hits with the background in linear light, as a camera does (a 60x highlight on a third of the lens
   // still reads white), keeping a pixel no sample hit exactly the clear colour and a fully hit one unchanged.
   const float3 cl = toLinear(u.clear.xyz);
   const float3 bg = toSrgb(toneMap(cl, int(u.p.y)));
   return float4(max(toSrgb(toneMap(cov * col + (1.0 - cov) * cl, int(u.p.y))) - (1.0 - cov) * bg, float3(0.0)) + (1.0 - cov) * u.clear.xyz, 1.0);
}


// R5 culling + LOD: one thread per copy. Outside the view: dropped. Under ptPx pixels across: a point. Otherwise: the mesh.
struct CullU { float4x4 viewProj; float4 info; }; // x count, y mesh radius, z width px, w point threshold px
kernel void cull_k(uint i [[thread_position_in_grid]], constant CullU& u [[buffer(0)]], const device float4x4* models [[buffer(1)]],
                   device uint* visMesh [[buffer(2)]], device uint* visPt [[buffer(3)]], device atomic_uint* cnt [[buffer(4)]])
{
   if (i >= uint(u.info.x)) return;
   const float4x4 m = models[i];
   const float3 c = m[3].xyz;
   const float scale = max(length(m[0].xyz), max(length(m[1].xyz), length(m[2].xyz)));
   const float r = u.info.y * scale;
   const float4 cl = u.viewProj * float4(c, 1.0);
   const float rx = r * length(float3(u.viewProj[0][0], u.viewProj[1][0], u.viewProj[2][0]));
   const float ry = r * length(float3(u.viewProj[0][1], u.viewProj[1][1], u.viewProj[2][1]));
   const float rw = r * length(float3(u.viewProj[0][3], u.viewProj[1][3], u.viewProj[2][3]));
   if (cl.w + rw < 0.0) return;
   if (abs(cl.x) - rx > cl.w + rw || abs(cl.y) - ry > cl.w + rw || cl.z - r * 0.0 > cl.w * 1.0 + rw * 2.0) return;
   const float px = rx / max(cl.w, 1e-4) * u.info.z;
   if (cl.w > 0.0 && px < u.info.w) visPt[atomic_fetch_add_explicit(&cnt[1], 1u, memory_order_relaxed)] = i;
   else visMesh[atomic_fetch_add_explicit(&cnt[0], 1u, memory_order_relaxed)] = i;
}
// Builds the two indirect draws from the counters, then clears them for the next frame.
kernel void args_k(device atomic_uint* cnt [[buffer(0)]], device uint* argsMesh [[buffer(1)]], device uint* argsPt [[buffer(2)]], constant uint& indexCount [[buffer(3)]])
{
   const uint m = atomic_load_explicit(&cnt[0], memory_order_relaxed), p = atomic_load_explicit(&cnt[1], memory_order_relaxed);
   argsMesh[0] = indexCount; argsMesh[1] = m; argsMesh[2] = 0; argsMesh[3] = 0; argsMesh[4] = 0;
   argsPt[0] = 1; argsPt[1] = p; argsPt[2] = 0; argsPt[3] = 0;
   atomic_store_explicit(&cnt[0], 0u, memory_order_relaxed); atomic_store_explicit(&cnt[1], 0u, memory_order_relaxed);
}
// Same varyings as VOut (uv, lp zero) so rp_fs and the MRT fragment link with it; Metal refuses a fragment input the
// vertex stage does not write.
struct VOutP { float4 pos [[position]]; float3 wp; float3 n; float2 uv; float3 lp; float3 tint; float ps [[point_size]]; uint iid [[flat]]; };
// Points are sub-detail copies: lit by the first light and the ambient only, no PBR, no shadows.
fragment float4 rp_fs(VOut in [[stage_in]], constant FrameU& f [[buffer(1)]], constant InstU& m [[buffer(2)]])
{
   const float3 n = normalize(in.n);
   float3 ld = float3(0.0, 1.0, 0.0), lc = float3(0.0);
   if (int(f.params.w) > 0)
   {
      const LightU L = f.lights[0];
      const int type = int(L.vec.w);
      ld = (type == 1 || type == 4 || type == 5) ? normalize(L.vec.xyz - in.wp) : normalize(L.vec.xyz);
      lc = L.color.xyz * L.terms.x;
   }
   float3 c = (float3(m.mat.base) * (f.ambient.xyz * 1.4 + lc * max(dot(n, ld), 0.0)) + float3(m.mat.emission)) * f.params.x;
   c = toneMap(c, int(f.params.y));
   return float4(toSrgb(c), 1.0);
}
vertex VOutP rp_vs(uint iid [[instance_id]], constant FrameU& f [[buffer(1)]], const device float4x4* models [[buffer(5)]], const device uint* vis [[buffer(6)]],
                   constant float& pxK [[buffer(7)]])
{
   const float4x4 m = models[vis[iid]];
   const float4 w = float4(m[3].xyz, 1.0);
   float4 c = f.viewProj * w;
   c.z = (c.z + c.w) * 0.5;
   c.y = -c.y;
   VOutP o; o.iid = 0u; o.tint = float3(1.0); o.pos = c; o.wp = w.xyz; o.n = normalize(f.eye.xyz - w.xyz); o.uv = float2(0.0); o.lp = float3(0.0);
   o.ps = clamp(length(m[0].xyz) * pxK / max(c.w, 1e-4), 1.5, 16.0); return o;
}
vertex VOut ri_vs(uint vid [[vertex_id]], uint iid [[instance_id]], const device float* v [[buffer(0)]], constant FrameU& f [[buffer(1)]],
                  const device float4x4* models [[buffer(5)]], const device uint* vis [[buffer(6)]])
{
   const float3 p = float3(v[vid * 6 + 0], v[vid * 6 + 1], v[vid * 6 + 2]);
   const float3 n = float3(v[vid * 6 + 3], v[vid * 6 + 4], v[vid * 6 + 5]);
   const float4x4 m = models[vis[iid]];
   const float4 w = m * float4(p, 1.0);
   float4 c = f.viewProj * w;
   c.z = (c.z + c.w) * 0.5;
   c.y = -c.y;
   VOut o; o.pos = c; o.wp = w.xyz; o.n = (m * float4(n, 0.0)).xyz; o.uv = float2(0.0); o.lp = p; o.cw = float3(0.0); o.tint = float3(1.0); o.orand = 0.0; o.iid = 0u; return o;
}
vertex VOut ri_vs_old(uint vid [[vertex_id]], uint iid [[instance_id]], const device float* v [[buffer(0)]], constant FrameU& f [[buffer(1)]],
                  const device float4x4* models [[buffer(5)]])
{
   const float3 p = float3(v[vid * 6 + 0], v[vid * 6 + 1], v[vid * 6 + 2]);
   const float3 n = float3(v[vid * 6 + 3], v[vid * 6 + 4], v[vid * 6 + 5]);
   const float4x4 m = models[iid];
   const float4 w = m * float4(p, 1.0);
   float4 c = f.viewProj * w;
   c.z = (c.z + c.w) * 0.5;
   c.y = -c.y;
   VOut o; o.pos = c; o.wp = w.xyz; o.n = (m * float4(n, 0.0)).xyz; o.uv = float2(0.0); o.lp = p; o.cw = float3(0.0); o.tint = float3(1.0); o.orand = 0.0; o.iid = 0u; return o; // uniform scale: the model's 3x3 turns normals
}
// Runs: consecutive instances sharing a mesh and material drawn in one instanced call; per-copy data from a buffer.
vertex VOut rr_vs(uint vid [[vertex_id]], uint iid [[instance_id]], const device float* v [[buffer(0)]], constant FrameU& f [[buffer(1)]],
                  const device InstU* ms [[buffer(10)]], constant uint& first [[buffer(11)]], const device float* uvs [[buffer(12)]],
                  const device float* wr [[buffer(13)]], const device uint* who [[buffer(14)]], const device packed_float3* tints [[buffer(15)]])
{
   const uint at = who[first + iid];
   const device InstU& m = ms[at];
   const float3 p = float3(v[vid * 6 + 0], v[vid * 6 + 1], v[vid * 6 + 2]);
   const float3 n = float3(v[vid * 6 + 3], v[vid * 6 + 4], v[vid * 6 + 5]);
   const float4 w = m.model * float4(p, 1.0);
   float4 c = f.viewProj * w;
   c.z = (c.z + c.w) * 0.5;
   c.y = -c.y;
   VOut o; o.pos = c; o.wp = w.xyz; o.n = (m.normalM * float4(n, 0.0)).xyz; o.uv = float2(uvs[vid * 2], uvs[vid * 2 + 1]); o.lp = p; o.cw = float3(wr[vid * 3], wr[vid * 3 + 1], wr[vid * 3 + 2]); o.tint = m.mat.tint > 0.5 ? float3(tints[vid]) : float3(1.0); o.orand = m.mat.objRand; o.iid = at + 1u; return o;
}
struct SOut { float4 pos [[position]]; };
vertex SOut shr_vs(uint vid [[vertex_id]], uint iid [[instance_id]], const device float* v [[buffer(0)]], constant float4x4& lvp [[buffer(1)]],
                   const device InstU* ms [[buffer(10)]], constant uint& first [[buffer(11)]], const device uint* who [[buffer(14)]])
{
   const float3 p = float3(v[vid * 6 + 0], v[vid * 6 + 1], v[vid * 6 + 2]);
   float4 c = lvp * (ms[who[first + iid]].model * float4(p, 1.0));
   c.z = (c.z + c.w) * 0.5;
   SOut o; o.pos = c; return o;
}
vertex SOut sh_vs(uint vid [[vertex_id]], const device float* v [[buffer(0)]], constant float4x4& lvp [[buffer(1)]], constant InstU& m [[buffer(2)]])
{
   const float3 p = float3(v[vid * 6 + 0], v[vid * 6 + 1], v[vid * 6 + 2]);
   float4 c = lvp * (m.model * float4(p, 1.0));
   c.z = (c.z + c.w) * 0.5;
   SOut o; o.pos = c; return o;
}

vertex SkyOut sky_vs(uint vid [[vertex_id]]) { const float2 p[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) }; SkyOut o; o.pos = float4(p[vid], 1.0, 1.0); return o; }
fragment float4 sky_fs(SkyOut in [[stage_in]], constant float4& clearSrgb [[buffer(0)]]) { return float4(clearSrgb.xyz, 1.0); }
// ---- Row 6.3 bloom on the finished picture (L and T): display values are expanded back toward radiance (x / (1 - x),
// the inverse of x / (1 + x)), thresholded, run down a 13-tap chain and up a tent chain, added, and compressed back.
struct BlU { float4 p; }; // x, y: 1 / source size; z threshold (radiance); w radius mix (up) or amount (composite)
constexpr sampler blS(filter::linear, address::clamp_to_edge);
float3 blExpand(float3 c) { const float3 l = toLinear(c); return l / max(1.0 - l, float3(1.0 / 64.0)); }
float3 blDown13(texture2d<float> t, float2 uv, float2 tx)
{
   const float3 a = t.sample(blS, uv + tx * float2(-2, -2)).rgb, b = t.sample(blS, uv + tx * float2(0, -2)).rgb, c = t.sample(blS, uv + tx * float2(2, -2)).rgb;
   const float3 d = t.sample(blS, uv + tx * float2(-2, 0)).rgb, e = t.sample(blS, uv).rgb, f = t.sample(blS, uv + tx * float2(2, 0)).rgb;
   const float3 g = t.sample(blS, uv + tx * float2(-2, 2)).rgb, h = t.sample(blS, uv + tx * float2(0, 2)).rgb, i = t.sample(blS, uv + tx * float2(2, 2)).rgb;
   const float3 j = t.sample(blS, uv + tx * float2(-1, -1)).rgb, k = t.sample(blS, uv + tx * float2(1, -1)).rgb;
   const float3 l = t.sample(blS, uv + tx * float2(-1, 1)).rgb, m = t.sample(blS, uv + tx * float2(1, 1)).rgb;
   return e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
}
fragment float4 bl_pre_fs(SkyOut in [[stage_in]], constant BlU& u [[buffer(0)]], texture2d<float> src [[texture(0)]],
                          texture2d<float> dst [[texture(1)]])
{
   const float2 uv = in.pos.xy / float2(dst.get_width(), dst.get_height());
   float3 c = float3(0.0);
   const float2 o[4] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, 1) };
   for (int k = 0; k < 4; k++) // 4 bilinear taps over the 4x4 block, each expanded (and Karis-weighted against fireflies)
   {
      const float3 e = blExpand(src.sample(blS, uv + o[k] * u.p.xy).rgb);
      c += e / (1.0 + dot(e, float3(0.2126, 0.7152, 0.0722)) * 0.25);
   }
   c *= 0.25;
   const float lum = dot(c, float3(0.2126, 0.7152, 0.0722));
   return float4(c * (max(lum - u.p.z, 0.0) / max(lum, 1e-4)), 1.0);
}
fragment float4 bl_down_fs(SkyOut in [[stage_in]], constant BlU& u [[buffer(0)]], texture2d<float> src [[texture(0)]],
                           texture2d<float> dst [[texture(1)]])
{
   return float4(blDown13(src, in.pos.xy / float2(dst.get_width(), dst.get_height()), u.p.xy), 1.0);
}
fragment float4 bl_up_fs(SkyOut in [[stage_in]], constant BlU& u [[buffer(0)]], texture2d<float> below [[texture(0)]],
                         texture2d<float> cur [[texture(1)]])
{
   const float2 uv = in.pos.xy / float2(cur.get_width(), cur.get_height()), tx = u.p.xy;
   float3 t = below.sample(blS, uv).rgb * 4.0;
   t += (below.sample(blS, uv + float2(tx.x, 0)).rgb + below.sample(blS, uv - float2(tx.x, 0)).rgb +
         below.sample(blS, uv + float2(0, tx.y)).rgb + below.sample(blS, uv - float2(0, tx.y)).rgb) * 2.0;
   t += below.sample(blS, uv + tx).rgb + below.sample(blS, uv - tx).rgb + below.sample(blS, uv + float2(tx.x, -tx.y)).rgb +
        below.sample(blS, uv + float2(-tx.x, tx.y)).rgb;
   return float4(mix(cur.read(uint2(in.pos.xy)).rgb, t / 16.0, u.p.w), 1.0);
}
fragment float4 bl_comp_fs(SkyOut in [[stage_in]], constant BlU& u [[buffer(0)]], texture2d<float> pic [[texture(0)]],
                           texture2d<float> bl [[texture(1)]])
{
   const uint2 px = uint2(in.pos.xy);
   const float3 e = blExpand(pic.read(px).rgb) + u.p.w * bl.sample(blS, in.pos.xy * u.p.xy).rgb;
   return float4(toSrgb(e / (1.0 + e)), 1.0);
}
// HDRI background, drawn first under the scene. MRT: linear * exposure with a = 0 (the resolve tonemaps it); direct: display.
struct BgU { float4x4 invVP; float4 p; float4 clr; }; // p: width, height, MRT, 1 = plain clear colour under fog (row 5.4); clr linear
fragment float4 bg_fs(SkyOut in [[stage_in]], constant BgU& u [[buffer(0)]], constant FrameU& f [[buffer(1)]], texture2d<float> et [[texture(9)]],
                      texture2d<float> visF [[texture(6)]])
{
   const float2 ndc = float2(2.0 * in.pos.x / u.p.x - 1.0, 2.0 * in.pos.y / u.p.y - 1.0); // row 0 is GL's bottom
   const float4 pw = u.invVP * float4(ndc, 1.0, 1.0);
   if (u.p.w > 0.5)
   {
      // Row 5.4: no HDRI behind, but the fog still lies in front of the clear colour; where it is thin keep the clear.
      const float4 a = visF.read(uint2(min(int2(in.pos.xy) / 2, int2(visF.get_width(), visF.get_height()) - 1)));
      const float3 c = u.clr.rgb * a.a + a.rgb * f.params.x;
      if (u.p.z > 0.5) return float4(c, a.a < 0.999 ? 1.0 : 0.0);
      return float4(toSrgb(toneMap(c, int(f.params.y))), 1.0);
   }
   float3 c = sampleEnv(f, et, normalize(pw.xyz / pw.w - f.eye.xyz), 0.0);
   if (visF.get_width() > 1) { const float4 a = visF.read(uint2(min(int2(in.pos.xy) / 2, int2(visF.get_width(), visF.get_height()) - 1))); c = c * a.a + a.rgb; } // row 5.4
   c *= f.params.x;
   if (u.p.z > 0.5) return float4(c, 0.0);
   c = toneMap(c, int(f.params.y));
   return float4(toSrgb(c), 1.0);
}
)";

   class MetalImage final : public SharedImage
   {
   public:
      MetalImage(id<MTLDevice> dev, id<MTLCommandQueue> q, id<MTLRenderPipelineState> pso, int w, int h, Format fmt)
          : mQueue(q), mPso(pso), mW(w), mH(h)
      {
         const bool half = fmt == Format::RGBA16F;
         mHalf = half;
         const int bpe = half ? 8 : 4;
         NSDictionary* props = @{
            (id)kIOSurfaceWidth : @(w), (id)kIOSurfaceHeight : @(h), (id)kIOSurfaceBytesPerElement : @(bpe),
            (id)kIOSurfacePixelFormat : @(half ? 'RGhA' : 'BGRA'),
         };
         mSurface = IOSurfaceCreate((__bridge CFDictionaryRef)props);
         if (!mSurface)
            return;
         MTLTextureDescriptor* d =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:(half ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm)
                                                               width:w height:h mipmapped:NO];
         d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite; // ShaderWrite: the upscaler's output
         d.storageMode = MTLStorageModeShared;
         mTex = [dev newTextureWithDescriptor:d iosurface:mSurface plane:0];
         CGLContextObj ctx = CGLGetCurrentContext();
         if (ctx && mTex)
         {
            glGenTextures(1, &mGl);
            glBindTexture(GL_TEXTURE_RECTANGLE, mGl);
            const CGLError err = half ? CGLTexImageIOSurface2D(ctx, GL_TEXTURE_RECTANGLE, GL_RGBA16F, w, h, GL_RGBA, GL_HALF_FLOAT, mSurface, 0)
                                      : CGLTexImageIOSurface2D(ctx, GL_TEXTURE_RECTANGLE, GL_RGBA, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, mSurface, 0);
            if (err != kCGLNoError)
            {
               glDeleteTextures(1, &mGl);
               mGl = 0;
            }
            glBindTexture(GL_TEXTURE_RECTANGLE, 0);
         }
      }
      ~MetalImage() override
      {
         if (mGl)
            glDeleteTextures(1, &mGl);
         if (mSurface)
            CFRelease(mSurface);
      }
      bool Ok() const { return mTex != nil && mGl != 0; }
      id<MTLTexture> Tex() const { return mTex; }
      bool Half() const { return mHalf; }
      int Width() const override { return mW; }
      int Height() const override { return mH; }
      unsigned int GlTexture() const override { return mGl; }

      bool DrawTestTriangle(const float clear[4], const float tri[3]) override
      {
         MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
         pass.colorAttachments[0].texture = mTex;
         pass.colorAttachments[0].loadAction = MTLLoadActionClear;
         pass.colorAttachments[0].storeAction = MTLStoreActionStore;
         pass.colorAttachments[0].clearColor = MTLClearColorMake(clear[0], clear[1], clear[2], clear[3]);
         id<MTLCommandBuffer> cb = [mQueue commandBuffer];
         id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
         [enc setRenderPipelineState:mPso];
         [enc setFragmentBytes:tri length:12 atIndex:0];
         [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
         [enc endEncoding];
         [cb commit];
         WaitChecked(cb, __func__);
         return cb.status == MTLCommandBufferStatusCompleted;
      }

   private:
      id<MTLCommandQueue> mQueue;
      id<MTLRenderPipelineState> mPso;
      IOSurfaceRef mSurface = nullptr;
      id<MTLTexture> mTex = nil;
      unsigned int mGl = 0;
      int mW, mH;
      bool mHalf = false;
   };


   using namespace rr;
   struct RInstH { uint64_t vb, ib, uvb, wr, cb, pad; float normalM[16]; R3dMatH mat; };
   static_assert(sizeof(RInstH) == 560, "RInst layout as the shader's");

   class MetalRaster final : public RasterRenderer
   {
   public:
      ~MetalRaster() override { if (mCleanWarm.joinable()) mCleanWarm.join(); }
      MetalRaster(id<MTLDevice> dev, id<MTLCommandQueue> q) : mDev(dev), mQueue(q)
      {
         NSError* err = nil;
         MTLCompileOptions* co = [MTLCompileOptions new];
         co.languageVersion = MslVersion();
         co.preprocessorMacros = AbMacros(nil);
         mLib = [dev newLibraryWithSource:kRasterShader options:co error:&err];
         if (!mLib)
            EngineFail(@"raster shader", err);
      }
      bool Ok() const { return mLib != nil; }
      // gKeepEngines: takes over what `o` compiled and uploaded. Left out on purpose: every history (samples, light,
      // shadow masks, last frame's places), the render targets, the counters that seed the noise, the scene's own
      // instance structures, and the caustics' photon buffer.
      MetalRaster(id<MTLDevice> dev, id<MTLCommandQueue> q, MetalRaster& o) : mDev(dev), mQueue(q)
      {
         mLib = o.mLib; mSrc = o.mSrc; mFieldKey = o.mFieldKey; mFieldLibBuilds = o.mFieldLibBuilds;
         mFsCache = std::move(o.mFsCache); mInvLib = o.mInvLib; mInvTried = o.mInvTried;
         mPrePso = o.mPrePso; mPsoRunInv = o.mPsoRunInv; mPsoRunDirInv = o.mPsoRunDirInv;
         // Pipeline()'s set, with the format and features it was built for; mFresh lets the first frame pick its
         // features as a new renderer does, instead of holding the last shot's.
         mPso = o.mPso; mVisPso = o.mVisPso; mDs = o.mDs; mDsEq = o.mDsEq; mDsBg = o.mDsBg;
         mFsFn = o.mFsFn; mFsDirFn = o.mFsDirFn; mArgEnc = o.mArgEnc;
         mShPso = o.mShPso; mShPsoRun = o.mShPsoRun; mPsoRun = o.mPsoRun; mPsoRunDir = o.mPsoRunDir; mPsoRunDirLite = o.mPsoRunDirLite;
         mResPso = o.mResPso; mPsoDir = o.mPsoDir; mPsoBatch = o.mPsoBatch; mPsoBatchMrt = o.mPsoBatchMrt;
         mPsoPt = o.mPsoPt; mPsoPtMrt = o.mPsoPtMrt; mCullPso = o.mCullPso; mArgsPso = o.mArgsPso;
         mAtPso = o.mAtPso; mCompPso = o.mCompPso; mTrPso = o.mTrPso; mWlPso = o.mWlPso;
         mBgPsoMrt = o.mBgPsoMrt; mBgPsoDir = o.mBgPsoDir;
         mFmt = o.mFmt; mFeat = o.mFeat; mFresh = true;
         mBlPre = o.mBlPre; mBlDown = o.mBlDown; mBlUp = o.mBlUp; mBlComp = o.mBlComp;
         mDofPso = o.mDofPso; mDofFmt = o.mDofFmt;
         mPtPso = o.mPtPso; mPtResPso = o.mPtResPso; mPtFmt = o.mPtFmt; mPtKind = o.mPtKind;
         mDnPrepPso = o.mDnPrepPso; mDnAtrousPso = o.mDnAtrousPso;
         mWhite = o.mWhite; mFogNone = o.mFogNone; mELut = o.mELut; mMapCache = std::move(o.mMapCache);
         mEnvTex = o.mEnvTex; mEnvCdf = o.mEnvCdf; mEnvRev = o.mEnvRev; mEnvDummy = o.mEnvDummy;
         if (o.mCleanWarm.joinable()) o.mCleanWarm.join();
         mCleanWarmed = o.mCleanWarmed;
         std::swap(mClean, o.mClean);
         for (int k = 0; k < 3; k++) mCleanBuf[k] = o.mCleanBuf[k];
         o.StashMeshes();
         mSpares = std::move(o.mSpares);
      }
      std::unique_ptr<RasterRenderer> Successor() override
      {
         @autoreleasepool
         {
            Finish(); // a deferred frame may still be drawing
            return Ok() ? std::unique_ptr<RasterRenderer>(new MetalRaster(mDev, mQueue, *this)) : nullptr;
         }
      }
      void TrimSpares() override { @autoreleasepool { mSpares.clear(); } }
   private:
      // Field material programs (row 1.3): their library spliced in at the marker; a new set recompiles the shader and
      // drops every pipeline, which the next Pipeline / PtPipeline / DepthOfField / EnsureInv rebuild from it. A
      // library that fails to compile (row 1.5): each program is compiled alone, the ones that fail are marked in the
      // registry (their error shows on the Field Pixel node, their materials draw the knobs) and the rest is built
      // once. mFieldKey becomes the key of what was built, which is the key the engine sends next frame.
      NSString* mSrc = nil;
      unsigned long long mFieldKey = 0;
      NSString* Src() const { return mSrc ? mSrc : kRasterShader; }
      static NSString* WithLib(const std::string& msl)
      {
         if (msl.empty()) return kRasterShader;
         return [kRasterShader stringByReplacingOccurrencesOfString:@"//@FLD_MAT_LIB@"
                                                         withString:[NSString stringWithUTF8String:msl.c_str()]];
      }
      void FieldLib(const engine::Frame& fr)
      {
         if (fr.fieldMslKey == mFieldKey)
            return;
         mFieldKey = fr.fieldMslKey;
         NSString* src = WithLib(fr.fieldMsl);
         NSError* err = nil;
         MTLCompileOptions* co = [MTLCompileOptions new];
         co.languageVersion = MslVersion();
         co.preprocessorMacros = AbMacros(nil);
         id<MTLLibrary> lib = [mDev newLibraryWithSource:src options:co error:&err];
         if (!lib)
         {
            // a user's program, not an engine failure: logged, its error goes to its node (registry), and
            // rhi::LastError stays free for the engine's own shaders
            NSLog(@"field material library: %@", err);
            std::vector<int> ids;
            for (const engine::Instance& in : fr.instances)
               if (in.fieldProgram != 0) ids.push_back(in.fieldProgram);
            Field::IsolateFailingPrograms(ids, Field::MaterialLang::Msl, [&](const std::string& one) -> std::string {
               NSError* e1 = nil;
               return [mDev newLibraryWithSource:WithLib(one) options:co error:&e1] ? std::string() : "MSL: " + FirstError(e1);
            });
            const std::string rest = Field::BuildMaterialLibrary(ids, Field::MaterialLang::Msl, mFieldKey);
            if (rest.empty() && mSrc == nil) return; // already the plain shader
            src = WithLib(rest);
            lib = [mDev newLibraryWithSource:src options:co error:&err];
            if (!lib && !rest.empty()) { src = kRasterShader; lib = [mDev newLibraryWithSource:src options:co error:&err]; }
            if (!lib) return;
         }
         mLib = lib;
         mSrc = src;
         mFieldLibBuilds++;
         mPso = nil; mFmt = MTLPixelFormatInvalid; mFsCache.clear(); mInvLib = nil;
         mPtPso = nil; mPtResPso = nil; mPtFmt = MTLPixelFormatInvalid; mCausPso = nil;
         mDofPso = nil;
         mInvTried = false; mPrePso = nil; mPsoRunInv = nil; mPsoRunDirInv = nil;
      }
      int mFieldLibBuilds = 0;
   public:
      int FieldLibraryBuilds() const override { return mFieldLibBuilds; }
      size_t GpuBytes() const override { return (size_t)mDev.currentAllocatedSize; }
   private:
      // tvb/tib/tuvb/tcount: the rays' mesh (row 4.3, a displaced copy), nil when the rays see the drawn one.
      struct Gpu
      {
         id<MTLBuffer> vb = nil, ib = nil, uvb = nil; NSUInteger count = 0; float lo[3], hi[3];
         // A flat mesh (a plane, a card) is seen from both sides, as GL's uTwoSided draws it and Cycles shades it.
         bool Flat() const { const float e[3] = { hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] }; const float mx = std::max({ e[0], e[1], e[2] }); return mx > 0.0f && std::min({ e[0], e[1], e[2] }) <= mx * 1e-4f; }
         id<MTLBuffer> tvb = nil, tib = nil, tuvb = nil; NSUInteger tcount = 0;
         id<MTLBuffer> wb = nil, twb = nil; // row 4.4: curvature, cavity per vertex (zeros when not baked)
         id<MTLBuffer> cb = nil, tcb = nil; // a colour per vertex, nil without one
         id<MTLBuffer> RT() const { return tvb ? tcb : cb; }
         id<MTLBuffer> RW() const { return tvb ? twb : wb; }
         id<MTLBuffer> RV() const { return tvb ? tvb : vb; }
         id<MTLBuffer> RI() const { return tvb ? tib : ib; }
         id<MTLBuffer> RU() const { return tvb ? tuvb : uvb; }
         NSUInteger RC() const { return tvb ? tcount : count; }
      };
   public:
      // Every per-frame entry point drains its own autorelease pool. The engine runs from C++ with no Cocoa event
      // loop draining one, so each frame's command buffers, encoders and descriptors (and the buffers they hold)
      // stayed alive: +420 MB a minute on the B4 soak, 5 GB footprint after 10 minutes.
      bool UploadMeshes(const std::vector<engine::MeshData>& meshes) override
      {
         @autoreleasepool
         {
            return UploadMeshesImpl(meshes);
         }
      }
      bool UploadMeshesImpl(const std::vector<engine::MeshData>& meshes)
      {
         FlushPending(); // C6: a deferred frame may still read the meshes this replaces
         mMeshGen++;
         if (gKeepEngines)
            return UploadKeeping(meshes);
         mMeshes.clear();
         // The old ray trees go before the new ones are built, so a movie whose meshes change never holds both.
         mBlas = [NSMutableArray array];
         mMgList.clear(); mMgSet.clear(); mMgBlas = [NSMutableArray array]; mMgKey = 0;
         for (const engine::MeshData& m : meshes)
         {
            Gpu g;
            if (!MakeGpu(m, g))
               return false;
            mMeshes.push_back(g);
         }
         return BuildBlas();
      }
      // gKeepEngines: a model and its ray structure, kept under the hash of what it holds.
      struct Kept { Gpu gpu; id<MTLAccelerationStructure> as = nil; uint64_t hash = 0; };
      std::vector<Kept> mSpares;
      std::vector<uint64_t> mHash; // each mesh's engine::HashMesh, 0 = not known or changed since
      void StashMeshes()
      {
         for (size_t i = 0; i < mMeshes.size() && i < mHash.size() && i < mBlas.count; i++)
            if (mHash[i] != 0 && !mBlasDirty[i] && !mBlasRefit[i] && !mBlasGone[i])
               mSpares.push_back({ mMeshes[i], mBlas[i], mHash[i] });
         mMeshes.clear();
         mHash.clear();
         mBlas = [NSMutableArray array];
      }
      // UploadMeshes when models are matched by content: one the shot before left here is moved into place with its ray
      // structure, the rest are made. What is left over goes as soon as the new set holds any geometry, before the
      // new structures are built.
      bool UploadKeeping(const std::vector<engine::MeshData>& meshes)
      {
         StashMeshes();
         mMgList.clear(); mMgSet.clear(); mMgBlas = [NSMutableArray array]; mMgKey = 0;
         const size_t n = meshes.size();
         std::vector<uint64_t> hash(n);
         std::vector<Kept> found(n);
         bool any = false;
         for (size_t i = 0; i < n; i++)
         {
            any = any || !meshes[i].indices.empty();
            hash[i] = engine::HashMesh(meshes[i]);
            auto it = std::find_if(mSpares.begin(), mSpares.end(), [&](const Kept& k) { return k.hash == hash[i]; });
            if (it == mSpares.end())
               continue;
            found[i] = *it;
            mSpares.erase(it);
         }
         if (any)
            mSpares.clear();
         mBlasDirty.assign(n, 0);
         mBlasRefit.assign(n, 0);
         mBlasGone.assign(n, 0);
         std::vector<size_t> make;
         for (size_t i = 0; i < n; i++)
         {
            if (found[i].hash == 0)
            {
               if (!MakeGpu(meshes[i], found[i].gpu))
                  return false;
               make.push_back(i);
            }
            mMeshes.push_back(found[i].gpu);
         }
         if (make.size() == n)
         {
            if (!BuildStill(make)) // adds them in order
               return false;
         }
         else
         {
            // BuildStill replaces by place, so every place is filled first: any structure stands in for a new mesh.
            id<MTLAccelerationStructure> stand = nil;
            for (const Kept& k : found)
               if (k.as) { stand = k.as; break; }
            for (size_t i = 0; i < n; i++)
               [mBlas addObject:found[i].as ? found[i].as : stand];
            if (!BuildStill(make))
               return false;
         }
         mHash = hash;
         return true;
      }
      // Built for meshes that hold still: smaller and quicker to trace than a refit-capable structure, then compacted.
      // In batches of about 64 MB, so the build space of a heavy scene never stands in memory all at once. A mesh whose
      // vertices later move gets a refit-capable one the first time they do (BuildTlas).
      bool BuildBlas()
      {
         mBlas = [NSMutableArray array];
         mBlasDirty.assign(mMeshes.size(), 0);
         mBlasRefit.assign(mMeshes.size(), 0);
         mBlasGone.assign(mMeshes.size(), 0);
         std::vector<size_t> all(mMeshes.size());
         for (size_t i = 0; i < all.size(); i++) all[i] = i;
         return BuildStill(all);
      }
      // The still structures of these meshes, in mesh order: put in their place, or added at the end.
      bool BuildStill(const std::vector<size_t>& which)
      {
         for (size_t at = 0; at < which.size();)
         {
            const size_t from = at;
            @autoreleasepool
            {
               NSMutableArray<id<MTLAccelerationStructure>>* full = [NSMutableArray array];
               id<MTLCommandBuffer> cb = [mQueue commandBuffer];
               id<MTLAccelerationStructureCommandEncoder> ae = [cb accelerationStructureCommandEncoder];
               id<MTLBuffer> sizes = [mDev newBufferWithLength:(which.size() - at) * 4 options:MTLResourceStorageModeShared];
               NSUInteger bytes = 0;
               for (; at < which.size() && bytes < (64u << 20); at++)
               {
                  MTLPrimitiveAccelerationStructureDescriptor* ad = BlasDesc(mMeshes[which[at]], false);
                  const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:ad];
                  id<MTLAccelerationStructure> as = [mDev newAccelerationStructureWithSize:sz.accelerationStructureSize];
                  id<MTLBuffer> scratch = [mDev newBufferWithLength:std::max<NSUInteger>(sz.buildScratchBufferSize, 16) options:MTLResourceStorageModePrivate];
                  if (!as || !scratch || !sizes)
                  {
                     [ae endEncoding];
                     return false;
                  }
                  [ae buildAccelerationStructure:as descriptor:ad scratchBuffer:scratch scratchBufferOffset:0];
                  [full addObject:as];
                  bytes += sz.accelerationStructureSize + sz.buildScratchBufferSize;
               }
               [ae endEncoding];
               ae = [cb accelerationStructureCommandEncoder];
               for (NSUInteger k = 0; k < full.count; k++)
                  [ae writeCompactedAccelerationStructureSize:full[k] toBuffer:sizes offset:k * 4];
               [ae endEncoding];
               [cb commit];
               WaitChecked(cb, __func__);
               if (cb.status != MTLCommandBufferStatusCompleted)
                  return false;
               cb = [mQueue commandBuffer];
               ae = [cb accelerationStructureCommandEncoder];
               for (NSUInteger k = 0; k < full.count; k++)
               {
                  const NSUInteger small = ((const uint32_t*)sizes.contents)[k];
                  id<MTLAccelerationStructure> as = small > 0 && small < full[k].size ? [mDev newAccelerationStructureWithSize:small] : nil;
                  if (as)
                     [ae copyAndCompactAccelerationStructure:full[k] toAccelerationStructure:as];
                  const size_t m = which[from + k];
                  if (m < mBlas.count) [mBlas replaceObjectAtIndex:m withObject:as ? as : full[k]];
                  else [mBlas addObject:as ? as : full[k]];
               }
               [ae endEncoding];
               [cb commit];
               WaitChecked(cb, __func__);
               if (cb.status != MTLCommandBufferStatusCompleted)
                  return false;
            }
         }
         return true;
      }
      // A final render whose copies are all merged never enters those meshes' own structures (a fifth of a garden's
      // memory): they make way for one triangle until something needs them again.
      void DropMerged(const engine::Frame& fr, const std::vector<int>& pick)
      {
         std::vector<char> in1(fr.instances.size(), 0), lone(mMeshes.size(), 0), used(mMeshes.size(), 0);
         for (int i : pick) in1[(size_t)i] = 1;
         for (size_t i = 0; i < fr.instances.size(); i++)
         {
            const int m = std::max(0, std::min(fr.instances[i].mesh, (int)mMeshes.size() - 1));
            (in1[i] ? used : lone)[(size_t)m] = 1;
         }
         for (size_t m = 0; m < used.size() && m < mBlas.count && m < mBlasGone.size(); m++)
         {
            if (!used[m] || lone[m] || mBlasGone[m] || mBlasRefit[m] || mBlasDirty[m])
               continue;
            if (!mBlasNone)
            {
               Gpu one = mMeshes[m];
               one.count = 3;
               MTLPrimitiveAccelerationStructureDescriptor* ad = BlasDesc(one, false);
               const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:ad];
               id<MTLAccelerationStructure> as = [mDev newAccelerationStructureWithSize:sz.accelerationStructureSize];
               id<MTLBuffer> scratch = [mDev newBufferWithLength:std::max<NSUInteger>(sz.buildScratchBufferSize, 16) options:MTLResourceStorageModePrivate];
               if (!as || !scratch)
                  return;
               id<MTLCommandBuffer> cb = [mQueue commandBuffer];
               id<MTLAccelerationStructureCommandEncoder> ae = [cb accelerationStructureCommandEncoder];
               [ae buildAccelerationStructure:as descriptor:ad scratchBuffer:scratch scratchBufferOffset:0];
               [ae endEncoding];
               [cb commit];
               WaitChecked(cb, __func__);
               if (cb.status != MTLCommandBufferStatusCompleted)
                  return;
               mBlasNone = as;
            }
            [mBlas replaceObjectAtIndex:m withObject:mBlasNone];
            mBlasGone[m] = 1;
         }
      }
      static void HMix(uint64_t& h, const void* p, size_t n)
      {
         const unsigned char* b = (const unsigned char*)p;
         size_t i = 0;
         for (; i + 8 <= n; i += 8) { uint64_t w; std::memcpy(&w, b + i, 8); h = (h ^ w) * 1099511628211ull; h ^= h >> 29; }
         for (; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
      }
      // What a ray may see of an instance: bit 0 every shadow caster; bit 1 the plain ones, which stop any light that
      // meets them, so the first hit found ends the ray; bit 2 the ones a shadow ray must look at (see-through,
      // cut out, or linked to let one light by); the rest every ray but a shadow ray.
      static uint32_t RayMask(const engine::Instance& in)
      {
         const uint32_t h = (uint32_t)in.rayHide;
         return 0xE0u | (in.castShadow ? 1u : 0u) | ((h & 16u) ? 0u : 2u) | ((h & 2u) ? 0u : 4u) | ((h & 4u) ? 0u : 8u) | ((h & 8u) ? 0u : 16u);
         // bit 0 shadow rays, 1 the camera, 2 diffuse bounces, 3 glossy, 4 through glass; 5-7 every ray (haze, light cache)
      }
      // An opacity map with no program over it: the tree marks it so a settle ray tests its holes on the way (cutBy in
      // the shader). Every other ray forces it solid, as it always was for them.
      static bool CutOut(const engine::Instance& in) { return in.mapOpacity >= 0 && in.fieldProgram == 0; }
      bool RayMergeable(const engine::Instance& in) const
      {
         return !in.moving && !in.farCopy && in.mesh >= 0 && in.mesh < (int)mMeshes.size() && !mMeshes[in.mesh].tvb && !mBlasRefit[in.mesh] && mMeshes[in.mesh].count >= 3;
      }
      // Still copies that overlap (plants, gravel, a street) merged into a few structures of about three million triangles,
      // each copy one geometry with its own transform: a ray walks one tree instead of entering dozens of copies,
      // which costs it a change of space every time. A final render puts them all in one (`whole`): the pieces overlap,
      // and a garden of ten million triangles traced 28 % faster and took 16 % less room as one tree than as four. The vertices are still stored once; only the tree grows.
      struct Merged { size_t first, count; };
      bool BuildMerged(const engine::Frame& fr, const std::vector<int>& pick, bool whole)
      {
         mMgList.clear(); mMgSet.clear();
         mMgBlas = [NSMutableArray array];
         if (pick.empty())
            return true;
         if (@available(macOS 13.0, *))
         {
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            std::vector<std::array<float, 3>> mid(pick.size());
            for (size_t i = 0; i < pick.size(); i++)
            {
               const engine::Instance& in = fr.instances[pick[i]];
               const Gpu& g = mMeshes[in.mesh];
               for (int k = 0; k < 3; k++)
               {
                  mid[i][k] = in.model[12 + k];
                  for (int a = 0; a < 3; a++) mid[i][k] += in.model[a * 4 + k] * 0.5f * (g.lo[a] + g.hi[a]);
                  lo[k] = std::min(lo[k], mid[i][k]); hi[k] = std::max(hi[k], mid[i][k]);
               }
            }
            // By what rays may see of them, then by place along a Morton curve.
            std::vector<std::pair<uint64_t, int>> order(pick.size());
            for (size_t i = 0; i < pick.size(); i++)
            {
               uint64_t code = (uint64_t)RayMask(fr.instances[pick[i]]) << 32;
               for (int k = 0; k < 3; k++)
               {
                  const uint32_t q = (uint32_t)std::min(1023.0f, std::max(0.0f, (mid[i][k] - lo[k]) / std::max(hi[k] - lo[k], 1e-9f) * 1023.0f));
                  for (int b = 0; b < 10; b++) code |= (uint64_t)((q >> b) & 1u) << (b * 3 + k);
               }
               order[i] = { code, pick[i] };
            }
            std::sort(order.begin(), order.end());
            const auto t0 = std::chrono::steady_clock::now();
            id<MTLBuffer> xf = [mDev newBufferWithLength:order.size() * sizeof(MTLPackedFloat4x3) options:MTLResourceStorageModeShared];
            if (!xf)
               return false;
            for (size_t i = 0; i < order.size(); i++)
            {
               const float* m = fr.instances[order[i].second].model;
               for (int c = 0; c < 4; c++) ((MTLPackedFloat4x3*)xf.contents)[i].columns[c] = MTLPackedFloat3Make(m[c * 4], m[c * 4 + 1], m[c * 4 + 2]);
               mMgList.push_back(order[i].second);
            }
            NSUInteger total = 0;
            for (size_t at = 0; at < order.size();)
            {
               @autoreleasepool
               {
                  NSMutableArray* geo = [NSMutableArray array];
                  const size_t first = at;
                  long long tris = 0;
                  for (; at < order.size() && (order[at].first >> 32) == (order[first].first >> 32); at++)
                  {
                     const Gpu& g = mMeshes[fr.instances[order[at].second].mesh];
                     if (at > first && tris + (long long)g.count / 3 > (whole ? std::max(kMergeChunk, kMergeTris) : kMergeChunk)) break;
                     tris += g.count / 3;
                     MTLAccelerationStructureTriangleGeometryDescriptor* gd = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
                     gd.vertexBuffer = g.vb; gd.vertexStride = 24; gd.indexBuffer = g.ib; gd.indexType = MTLIndexTypeUInt32;
                     gd.triangleCount = g.count / 3; gd.opaque = !CutOut(fr.instances[order[at].second]);
                     gd.transformationMatrixBuffer = xf; gd.transformationMatrixBufferOffset = at * sizeof(MTLPackedFloat4x3);
                     [geo addObject:gd];
                  }
                  MTLPrimitiveAccelerationStructureDescriptor* ad = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
                  ad.geometryDescriptors = geo;
                  ad.usage = StillUsage();
                  const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:ad];
                  id<MTLAccelerationStructure> as = [mDev newAccelerationStructureWithSize:sz.accelerationStructureSize];
                  id<MTLBuffer> scratch = [mDev newBufferWithLength:std::max<NSUInteger>(sz.buildScratchBufferSize, 16) options:MTLResourceStorageModePrivate];
                  id<MTLBuffer> small = [mDev newBufferWithLength:4 options:MTLResourceStorageModeShared];
                  if (!as || !scratch || !small)
                     return false;
                  id<MTLCommandBuffer> cb = [mQueue commandBuffer];
                  id<MTLAccelerationStructureCommandEncoder> ae = [cb accelerationStructureCommandEncoder];
                  [ae buildAccelerationStructure:as descriptor:ad scratchBuffer:scratch scratchBufferOffset:0];
                  [ae endEncoding];
                  ae = [cb accelerationStructureCommandEncoder];
                  [ae writeCompactedAccelerationStructureSize:as toBuffer:small offset:0];
                  [ae endEncoding];
                  [cb commit];
                  WaitChecked(cb, __func__);
                  if (cb.status != MTLCommandBufferStatusCompleted)
                     return false;
                  const NSUInteger want = *(const uint32_t*)small.contents;
                  id<MTLAccelerationStructure> tight = want > 0 && want < as.size ? [mDev newAccelerationStructureWithSize:want] : nil;
                  if (tight)
                  {
                     cb = [mQueue commandBuffer];
                     ae = [cb accelerationStructureCommandEncoder];
                     [ae copyAndCompactAccelerationStructure:as toAccelerationStructure:tight];
                     [ae endEncoding];
                     [cb commit];
                     WaitChecked(cb, __func__);
                     if (cb.status != MTLCommandBufferStatusCompleted)
                        return false;
                  }
                  [mMgBlas addObject:tight ? tight : as];
                  total += (tight ? tight : as).size;
                  mMgSet.push_back({ first, at - first });
               }
            }
            if (std::getenv("INFINITE_ENGINE_PROF"))
               std::fprintf(stderr, "ENGINE_PROF merged copies=%lu structures=%lu mb=%.0f ms=%.0f\n", (unsigned long)mMgList.size(), (unsigned long)mMgSet.size(), total / 1048576.0,
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            return true;
         }
         return false;
      }
      // Instances change every frame; the instance structure is rebuilt in the frame's command buffer, only when
      // its key (models, meshes, shadow flags, clusters) changed or a BLAS was refitted.
      bool BuildTlas(id<MTLCommandBuffer> cb, const engine::Frame& fr, bool mergeNow = false)
      {
         const NSUInteger n = fr.instances.size();
         if (n == 0 || mBlas.count == 0)
            return false;
         bool anyDirty = false;
         for (char c : mBlasDirty) anyDirty |= c != 0;
         if (anyDirty)
         {
            // Each refit gets its own slice of one scratch buffer, so refits in one encoder never share scratch.
            std::vector<std::pair<size_t, NSUInteger>> jobs;
            NSUInteger total = 0;
            for (size_t i = 0; i < mBlasDirty.size() && i < mBlas.count; i++)
               if (mBlasDirty[i] && !mBlasRefit[i])
               {
                  // The first time this mesh moves: from here on it is refitted, so it needs the structure that can be.
                  MTLPrimitiveAccelerationStructureDescriptor* ad = BlasDesc(mMeshes[i], true);
                  const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:ad];
                  id<MTLAccelerationStructure> as = [mDev newAccelerationStructureWithSize:sz.accelerationStructureSize];
                  id<MTLBuffer> scratch = [mDev newBufferWithLength:std::max<NSUInteger>(sz.buildScratchBufferSize, 16) options:MTLResourceStorageModePrivate];
                  if (!as || !scratch)
                     return false;
                  id<MTLAccelerationStructureCommandEncoder> be = [cb accelerationStructureCommandEncoder];
                  [be buildAccelerationStructure:as descriptor:ad scratchBuffer:scratch scratchBufferOffset:0];
                  [be endEncoding];
                  [mBlas replaceObjectAtIndex:i withObject:as];
                  mBlasRefit[i] = 1;
                  mBlasDirty[i] = 0;
                  if (i < mBlasGone.size()) mBlasGone[i] = 0;
               }
               else if (mBlasDirty[i])
               {
                  const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:BlasDesc(mMeshes[i], true)];
                  jobs.emplace_back(i, total);
                  total += (std::max<NSUInteger>(sz.refitScratchBufferSize, 16) + 255) & ~(NSUInteger)255;
               }
            if (total > 0 && (!mRefitScratch || mRefitScratch.length < total))
               mRefitScratch = [mDev newBufferWithLength:total options:MTLResourceStorageModePrivate];
            id<MTLAccelerationStructureCommandEncoder> re = jobs.empty() ? nil : [cb accelerationStructureCommandEncoder];
            for (const auto& j : jobs)
            {
               [re refitAccelerationStructure:mBlas[j.first] descriptor:BlasDesc(mMeshes[j.first], true) destination:nil
                                scratchBuffer:mRefitScratch scratchBufferOffset:j.second];
               mBlasDirty[j.first] = 0;
            }
            [re endEncoding];
         }
         // A copy whose place changed is left out of the merged tree from then on: an animated part (an exploded view, a
         // turning lid) would otherwise have the whole tree built again every frame. On its own it only needs its matrix
         // in the instance structure. In the live view it may come back after two seconds or so at rest.
         constexpr int kRest = 120;
         if (mMovedGen != mMeshGen || mWasModel.size() != n * 16)
         {
            mMovedGen = mMeshGen;
            mWasModel.assign(n * 16, 0.0f);
            for (size_t i = 0; i < n; i++) std::memcpy(&mWasModel[i * 16], fr.instances[i].model, 64);
            mMovedFor.assign(n, 0);
         }
         for (size_t i = 0; i < n; i++)
            if (std::memcmp(&mWasModel[i * 16], fr.instances[i].model, 64) != 0)
            {
               std::memcpy(&mWasModel[i * 16], fr.instances[i].model, 64);
               mMovedFor[i] = kRest;
            }
            else if (mMovedFor[i] > 0 && !mergeNow)
               mMovedFor[i]--;
         // What to merge: still copies, up to kMergeTris triangles in all.
         std::vector<int> pick;
         if (kMergeTris > 0 && n > 1)
            if (@available(macOS 13.0, *))
            {
               for (size_t i = 0; i < n; i++) if (mMovedFor[i] == 0 && RayMergeable(fr.instances[i])) pick.push_back((int)i);
               // Too much to hold: whole meshes stay out, the ones with the fewest copies first (a lone big object wins
               // least, a ray enters it once). If over a quarter of the copies would stay out nothing is merged: with
               // half a garden merged a ray still enters every plant of the other half.
               std::vector<long long> copies(mMeshes.size(), 0);
               long long total = 0;
               for (int i : pick) { copies[fr.instances[i].mesh]++; total += (long long)mMeshes[fr.instances[i].mesh].count / 3; }
               if (total > kMergeTris)
               {
                  std::vector<int> order;
                  for (size_t m = 0; m < copies.size(); m++) if (copies[m] > 0) order.push_back((int)m);
                  std::sort(order.begin(), order.end(), [&](int a, int b) {
                     return copies[a] != copies[b] ? copies[a] < copies[b] : mMeshes[a].count != mMeshes[b].count ? mMeshes[a].count > mMeshes[b].count : a < b; });
                  size_t out = 0;
                  for (int m : order)
                  {
                     if (total <= kMergeTris) break;
                     total -= copies[m] * (long long)(mMeshes[m].count / 3);
                     out += (size_t)copies[m]; copies[m] = 0;
                  }
                  if (out * 4 > pick.size()) pick.clear();
                  pick.erase(std::remove_if(pick.begin(), pick.end(), [&](int i) { return copies[fr.instances[i].mesh] == 0; }), pick.end());
               }
               if (pick.size() < 2) pick.clear();
            }
         uint64_t ck = 1469598103934665603ull;
         HMix(ck, &mMeshGen, 8);
         for (int i : pick)
         {
            const uint32_t rm = RayMask(fr.instances[i]) | (CutOut(fr.instances[i]) ? 256u : 0u);
            HMix(ck, &i, 4); HMix(ck, &fr.instances[i].mesh, 4); HMix(ck, &rm, 4); HMix(ck, fr.instances[i].model, 64);
         }
         if (pick.empty()) ck = 0;
         // Merge only what held still since the last frame. A moving scatter (B4's animated shell) would rebuild every
         // structure each frame and wait on it (172 ms a frame at B4 m, 43 ms unmerged); its copies stay plain TLAS
         // instances, which rebuild in the frame. A still scatter merges from its second frame.
         // A final render (many samples in one go) merges at once: its one frame has no second.
         const bool still = mergeNow || ck == mMgCand;
         mMgCand = ck;
         if (!still && ck != mMgKey) { pick.clear(); ck = 0; }
         if (ck != mMgKey)
         {
            if (mergeNow && !pick.empty()) DropMerged(fr, pick);
            if (!BuildMerged(fr, pick, mergeNow)) { mMgList.clear(); mMgSet.clear(); mMgBlas = [NSMutableArray array]; ck = 0; }
            mMgKey = ck;
         }
         uint64_t tk = ck ^ 0x9e3779b97f4a7c15ull;
         HMix(tk, &mMeshGen, 8);
         HMix(tk, &n, sizeof(n));
         // Entries: the merged structures (each under its first copy's record), then the lone instances; after them the
         // records of the merged copies that have no entry of their own.
         mTlasSrc.clear(); mTlasLink.clear();
         std::vector<char> in1(n, 0);
         for (int i : mMgList) in1[(size_t)i] = 1;
         std::vector<size_t> back;
         for (size_t i = 0; i < n; i++)
         {
            const int m = fr.instances[i].mesh;
            if (!in1[i] && m >= 0 && m < (int)mBlasGone.size() && mBlasGone[(size_t)m]) { mBlasGone[(size_t)m] = 0; back.push_back((size_t)m); }
         }
         if (!back.empty())
         {
            if (!BuildStill(back))
            {
               for (size_t m : back) mBlasGone[m] = 1;
               return false;
            }
            mTlasValid = false;
         }
         for (const Merged& m : mMgSet) mTlasSrc.push_back(mMgList[m.first]);
         for (size_t i = 0; i < n; i++)
         {
            if (in1[i]) continue;
            const engine::Instance& in = fr.instances[i];
            const uint32_t rm = RayMask(in) | (CutOut(in) ? 256u : 0u);
            HMix(tk, in.model, 64); HMix(tk, &in.mesh, 4); HMix(tk, &rm, 4);
            mTlasSrc.push_back((int)i);
         }
         const NSUInteger ne = mTlasSrc.size();
         for (const Merged& m : mMgSet)
         {
            mTlasLink.push_back((uint32_t)mTlasSrc.size() - 1u); // geometry g >= 1 is record link + g
            for (size_t k = 1; k < m.count; k++) mTlasSrc.push_back(mMgList[m.first + k]);
         }
         if (mTlasValid && mTlas && !anyDirty && tk == mTlasKey)
            return true;
         std::vector<MTLAccelerationStructureInstanceDescriptor> d(ne);
         for (NSUInteger e = 0; e < ne; e++)
         {
            MTLAccelerationStructureInstanceDescriptor& o = d[e];
            o.intersectionFunctionTableOffset = 0;
            const engine::Instance& in = fr.instances[(size_t)mTlasSrc[e]];
            const bool whole = e < mMgSet.size();
            o.options = whole ? MTLAccelerationStructureInstanceOptionNone // each copy says for itself
                              : CutOut(in) ? MTLAccelerationStructureInstanceOptionNonOpaque : MTLAccelerationStructureInstanceOptionOpaque;
            for (int c = 0; c < 4; c++)
               o.transformationMatrix.columns[c] = whole ? MTLPackedFloat3Make(c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f)
                                                         : MTLPackedFloat3Make(in.model[c * 4 + 0], in.model[c * 4 + 1], in.model[c * 4 + 2]);
            o.mask = RayMask(in);
            o.accelerationStructureIndex = whole ? (uint32_t)(mBlas.count + e) : (uint32_t)std::max(0, std::min(in.mesh, (int)mBlas.count - 1));
         }
         NSArray* all = mMgBlas.count ? [mBlas arrayByAddingObjectsFromArray:mMgBlas] : mBlas;
         id<MTLBuffer> db = [mDev newBufferWithBytes:d.data() length:ne * sizeof(d[0]) options:MTLResourceStorageModeShared];
         MTLInstanceAccelerationStructureDescriptor* td = [MTLInstanceAccelerationStructureDescriptor descriptor];
         td.instanceCount = ne;
         td.instanceDescriptorBuffer = db;
         td.instancedAccelerationStructures = all;
         const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:td];
         if (!mTlas || mTlas.size < sz.accelerationStructureSize)
            mTlas = [mDev newAccelerationStructureWithSize:sz.accelerationStructureSize];
         if (!mTlasScratch || mTlasScratch.length < sz.buildScratchBufferSize)
            mTlasScratch = [mDev newBufferWithLength:sz.buildScratchBufferSize options:MTLResourceStorageModePrivate];
         if (!mTlas || !mTlasScratch)
            return false;
         id<MTLAccelerationStructureCommandEncoder> ae = [cb accelerationStructureCommandEncoder];
         [ae buildAccelerationStructure:mTlas descriptor:td scratchBuffer:mTlasScratch scratchBufferOffset:0];
         [ae endEncoding];
         mTlasKey = tk; mTlasValid = true;
         return true;
      }
      // Residency for the ray passes: the merged structures besides the meshes'.
      void UseMerged(id<MTLRenderCommandEncoder> e)
      {
         for (id<MTLAccelerationStructure> b in mMgBlas) [e useResource:b usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
      }
      // The rays' records: one for each entry, then the merged copies' (see BuildTlas).
      template <typename FillFn>
      std::vector<RInstH> RayInfo(const engine::Frame& fr, bool useSrc, FillFn fill)
      {
         const size_t ne = useSrc ? mTlasSrc.size() : fr.instances.size();
         std::vector<RInstH> info(ne + 1);
         for (size_t e = 0; e < ne; e++)
         {
            const engine::Instance& in = fr.instances[useSrc ? (size_t)mTlasSrc[e] : e];
            RInstH& o = info[e]; o = {};
            fill(in, o.mat);
            std::memcpy(o.normalM, in.normalMatrix, 64);
            if (useSrc && e < mTlasLink.size()) std::memcpy(&o.normalM[15], &mTlasLink[e], 4);
            if (in.mesh >= 0 && in.mesh < (int)mMeshes.size())
            {
               const Gpu& g = mMeshes[in.mesh];
               o.vb = g.RV().gpuAddress; o.ib = g.RI().gpuAddress; o.uvb = g.RU().gpuAddress; o.wr = g.RW() ? g.RW().gpuAddress : 0; o.cb = g.RT() ? g.RT().gpuAddress : 0;
               if (g.tvb) o.mat.mapNormal = 0.0f; // row 4.3: the relief is geometry now; its bump would count twice
            }
         }
         return info;
      }
      // The HDRI as a mipmapped half-float texture, re-uploaded only when its revision changes; a 1x1 stand-in
      // otherwise so the shaders always have a texture bound at 9.
      // E(mu, r): directional albedo of the settle tracer's specular lobe (GGX, height-correlated Smith) at F = 1,
      // by quadrature over half vectors drawn from the NDF. 16x16, x = nV, y = roughness; ptMs reads it.
      id<MTLTexture> ELut()
      {
         if (mELut)
            return mELut;
         const int kN = 16;
         std::vector<uint16_t> e((size_t)kN * kN);
         for (int y = 0; y < kN; y++)
            for (int x = 0; x < kN; x++)
            {
               const float mu = (x + 0.5f) / kN, r = (y + 0.5f) / kN;
               const float a = std::max(0.002f, r * r), a2 = a * a;
               const int n1 = 64, n2 = 128;
               double sum = 0.0;
               for (int i = 0; i < n1; i++)
                  for (int j = 0; j < n2; j++)
                  {
                     const float u1 = (i + 0.5f) / n1, ph = 6.2831853f * (j + 0.5f) / n2;
                     const float ct = std::sqrt((1.0f - u1) / (1.0f + (a2 - 1.0f) * u1)), st = std::sqrt(std::max(0.0f, 1.0f - ct * ct));
                     const float vh = std::sqrt(std::max(0.0f, 1.0f - mu * mu)) * st * std::cos(ph) + mu * ct;
                     const float nl = 2.0f * vh * ct - mu;
                     if (vh <= 0.0f || nl <= 0.0f)
                        continue;
                     const float gV = nl * std::sqrt(a2 + (1.0f - a2) * mu * mu), gL = mu * std::sqrt(a2 + (1.0f - a2) * nl * nl);
                     sum += (0.5f / (gV + gL)) * nl * 4.0f * vh / std::max(ct, 1e-6f); // Vis * nL / pdf, pdf = D nH / (4 vH)
                  }
               e[(size_t)y * kN + x] = (uint16_t)std::lround(std::min(1.0, std::max(0.0, sum / (n1 * n2))) * 65535.0);
            }
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Unorm width:kN height:kN mipmapped:NO];
         d.usage = MTLTextureUsageShaderRead;
         mELut = [mDev newTextureWithDescriptor:d];
         [mELut replaceRegion:MTLRegionMake2D(0, 0, kN, kN) mipmapLevel:0 withBytes:e.data() bytesPerRow:kN * sizeof(uint16_t)];
         return mELut;
      }
      id<MTLTexture> mELut = nil;
      // The HDRI's sampling table for the path tracer (envPick / envPdf in the shader): luminance times sin(theta)
      // on a 256 x 128 grid, as cumulative chances per row, over rows, and each cell's density.
      void BuildEnvCdf(const engine::Frame& fr)
      {
         const int NX = 256, NY = 128;
         std::vector<double> w((size_t)NX * NY, 0.0);
         double total = 0.0;
         for (int cy = 0; cy < NY; cy++)
         {
            const int y0 = cy * fr.envH / NY, y1 = std::max(y0 + 1, (cy + 1) * fr.envH / NY);
            const double st = std::sin(((double)cy + 0.5) / NY * 3.14159265358979);
            for (int cx = 0; cx < NX; cx++)
            {
               const int x0 = cx * fr.envW / NX, x1 = std::max(x0 + 1, (cx + 1) * fr.envW / NX);
               double sum = 0.0;
               for (int y = y0; y < y1 && y < fr.envH; y++)
                  for (int x = x0; x < x1 && x < fr.envW; x++)
                  {
                     const float* px = fr.envPixels + ((size_t)y * fr.envW + x) * 3;
                     const float l = 0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2];
                     sum += std::isfinite(l) ? std::min(std::max(l, 0.0f), 65504.0f) : 0.0f;
                  }
               w[(size_t)cy * NX + cx] = sum / ((double)(y1 - y0) * (x1 - x0)) * st;
               total += w[(size_t)cy * NX + cx];
            }
         }
         mEnvCdf = nil;
         if (!(total > 0.0))
            return;
         const double floorW = total / ((double)NX * NY) * 1e-3; // no direction has zero chance
         total += floorW * NX * NY;
         std::vector<float> t((size_t)NX * (2 * NY + 1), 0.0f);
         double rows = 0.0;
         for (int cy = 0; cy < NY; cy++)
         {
            double row = 0.0;
            for (int cx = 0; cx < NX; cx++) row += w[(size_t)cy * NX + cx] + floorW;
            double run = 0.0;
            for (int cx = 0; cx < NX; cx++)
            {
               const double c = w[(size_t)cy * NX + cx] + floorW;
               run += c;
               t[(size_t)cy * NX + cx] = cx == NX - 1 ? 1.0f : (float)(run / row);
               t[(size_t)(NY + 1 + cy) * NX + cx] = (float)(c / total * NX * NY);
            }
            rows += row;
            t[(size_t)NY * NX + cy] = cy == NY - 1 ? 1.0f : (float)(rows / total);
         }
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:NX height:2 * NY + 1 mipmapped:NO];
         d.usage = MTLTextureUsageShaderRead;
         d.storageMode = MTLStorageModeShared;
         mEnvCdf = [mDev newTextureWithDescriptor:d];
         [mEnvCdf replaceRegion:MTLRegionMake2D(0, 0, NX, 2 * NY + 1) mipmapLevel:0 withBytes:t.data() bytesPerRow:(NSUInteger)NX * 4];
      }
      bool EnsureEnv(const engine::Frame& fr)
      {
         const bool want = fr.envPixels != nullptr && fr.envW > 0 && fr.envH > 0;
         if (want && (!mEnvTex || mEnvRev != fr.envRev || (int)mEnvTex.width != fr.envW || (int)mEnvTex.height != fr.envH))
         {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                         width:fr.envW height:fr.envH mipmapped:YES];
            d.usage = MTLTextureUsageShaderRead;
            d.storageMode = MTLStorageModeShared;
            mEnvTex = [mDev newTextureWithDescriptor:d];
            if (!mEnvTex)
               return false;
            std::vector<__fp16> h((size_t)fr.envW * fr.envH * 4);
            for (size_t i = 0, n = (size_t)fr.envW * fr.envH; i < n; i++)
            {
               for (int k = 0; k < 3; k++)
               {
                  const float v = fr.envPixels[i * 3 + k];
                  h[i * 4 + k] = (__fp16)(std::isfinite(v) ? std::min(std::max(v, 0.0f), 65504.0f) : 0.0f);
               }
               h[i * 4 + 3] = (__fp16)1.0f;
            }
            [mEnvTex replaceRegion:MTLRegionMake2D(0, 0, fr.envW, fr.envH) mipmapLevel:0 withBytes:h.data() bytesPerRow:(NSUInteger)fr.envW * 8];
            id<MTLCommandBuffer> cb = [mQueue commandBuffer];
            id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
            [be generateMipmapsForTexture:mEnvTex];
            [be endEncoding];
            [cb commit];
            WaitChecked(cb, __func__);
            mEnvRev = fr.envRev;
            BuildEnvCdf(fr);
         }
         if (!want && !mEnvDummy)
         {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:1 height:1 mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead;
            d.storageMode = MTLStorageModeShared;
            mEnvDummy = [mDev newTextureWithDescriptor:d];
            const __fp16 z[4] = { 0, 0, 0, 1 };
            [mEnvDummy replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:z bytesPerRow:8];
         }
         mEnvBound = want ? mEnvTex : mEnvDummy;
         return want && mEnvTex != nil;
      }
      // Per-instance hit data for the ray passes. A buffer, not inline bytes: inline is capped at 4 KB (~36 objects).
      template <typename T> id<MTLBuffer> InfoBuffer(const std::vector<T>& v)
      {
         const NSUInteger len = std::max<NSUInteger>(v.size() * sizeof(T), 16);
         if (!mInfoBuf || mInfoBuf.length < len)
            mInfoBuf = [mDev newBufferWithLength:len * 2 options:MTLResourceStorageModeShared];
         if (mInfoBuf && !v.empty())
            std::memcpy(mInfoBuf.contents, v.data(), v.size() * sizeof(T));
         return mInfoBuf;
      }
   public:
      bool UpdateMesh(int index, const engine::MeshData& m) override
      {
         @autoreleasepool
         {
            return UpdateMeshImpl(index, m);
         }
      }
      bool UpdateMeshImpl(int index, const engine::MeshData& m)
      {
         FlushPending();
         if (index < 0 || index >= (int)mMeshes.size() || index >= (int)mBlas.count)
            return false;
         mMeshGen++;
         if ((size_t)index < mHash.size())
            mHash[(size_t)index] = 0; // moving: its buffers and structure change in place
         Gpu& cur = mMeshes[(size_t)index];
         if (!cur.tvb && m.tracePosNormal.empty() && cur.count == m.indices.size() && cur.vb.length == std::max<size_t>(m.posNormal.size() * 4, 4) &&
             std::memcmp(cur.ib.contents, m.indices.data(), m.indices.size() * 4) == 0)
         {
            // Same topology: write the vertices in place (the last frame has completed) and refit next frame.
            std::memcpy(cur.vb.contents, m.posNormal.data(), m.posNormal.size() * 4);
            cur.uvb = UvBuffer(m);
            cur.wb = WearBuffer(m.wear, m.posNormal.size() / 6);
            cur.cb = TintBuffer(m.tint, m.posNormal.size() / 6);
            for (int k = 0; k < 3; k++) { cur.lo[k] = 1e30f; cur.hi[k] = -1e30f; }
            for (size_t i = 0; i + 5 < m.posNormal.size(); i += 6)
               for (int k = 0; k < 3; k++)
               {
                  cur.lo[k] = std::min(cur.lo[k], m.posNormal[i + k]);
                  cur.hi[k] = std::max(cur.hi[k], m.posNormal[i + k]);
               }
            if (mBlasDirty.size() != mMeshes.size())
               mBlasDirty.assign(mMeshes.size(), 0);
            mBlasDirty[(size_t)index] = 1; mShapeNews = true;
            return true;
         }
         Gpu g;
         if (!MakeGpu(m, g))
            return false;
         id<MTLAccelerationStructure> as = BuildOneBlas(g);
         if (!as)
            return false;
         mMeshes[index] = g;
         [mBlas replaceObjectAtIndex:(NSUInteger)index withObject:as];
         if ((size_t)index < mBlasDirty.size())
            mBlasDirty[(size_t)index] = 0;
         if ((size_t)index < mBlasRefit.size())
            mBlasRefit[(size_t)index] = 1;
         if ((size_t)index < mBlasGone.size())
            mBlasGone[(size_t)index] = 0;
         return true;
      }
   private:
      // Three floats per vertex (curvature, cavity, attr; zeros when the mesh has none), read by rr_vs and the ray hits.
      id<MTLBuffer> TintBuffer(const std::vector<float>& c, size_t nv)
      {
         return c.empty() || c.size() != nv * 3 ? nil : [mDev newBufferWithBytes:c.data() length:c.size() * 4 options:MTLResourceStorageModeShared];
      }
      id<MTLBuffer> WearBuffer(const std::vector<float>& w, size_t nv)
      {
         const size_t len = std::max<size_t>(nv * 12, 12);
         if (w.size() == nv * 3 && nv > 0)
            return [mDev newBufferWithBytes:w.data() length:len options:MTLResourceStorageModeShared];
         id<MTLBuffer> b = [mDev newBufferWithLength:len options:MTLResourceStorageModeShared];
         std::memset(b.contents, 0, len);
         return b;
      }
      id<MTLBuffer> UvBuffer(const engine::MeshData& m)
      {
         const size_t nv = m.posNormal.size() / 6;
         const size_t len = std::max<size_t>(nv * 8, 8);
         if (m.uv.size() == nv * 2 && nv > 0)
            return [mDev newBufferWithBytes:m.uv.data() length:len options:MTLResourceStorageModeShared];
         id<MTLBuffer> b = [mDev newBufferWithLength:len options:MTLResourceStorageModeShared];
         std::memset(b.contents, 0, len);
         return b;
      }
      // Material maps: RGBA8 with a full mip chain, cached by TextureData::key; the frame's 16 slots (texture 10..25),
      // unused ones a 1x1 white. mMapMean: each slot's mean linear colour, for the ray passes' hit albedo.
      struct MapTex { unsigned long long key = 0; id<MTLTexture> tex = nil; float mean[3] = { 1, 1, 1 }; bool used = false; };
      std::vector<MapTex> mMapCache;
      id<MTLTexture> mMapSlot[engine::kMaxTextures] = {};
      float mMapMean[engine::kMaxTextures][3] = {};
      id<MTLTexture> mWhite = nil;
      void PrepareMaps(id<MTLCommandBuffer> cb, const engine::Frame& fr)
      {
         if (!mWhite)
         {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
            mWhite = [mDev newTextureWithDescriptor:d];
            const uint8_t w[4] = { 255, 255, 255, 255 };
            [mWhite replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:w bytesPerRow:4];
         }
         const bool keepMaps = gKeepEngines && fr.instances.empty(); // a patch's first frames draw nothing: its maps may be here already
         for (auto& c : mMapCache) c.used = keepMaps;
         id<MTLBlitCommandEncoder> blit = nil;
         for (int i = 0; i < engine::kMaxTextures; i++)
         {
            mMapSlot[i] = mWhite;
            mMapMean[i][0] = mMapMean[i][1] = mMapMean[i][2] = 1.0f;
            if (i >= (int)fr.textures.size())
               continue;
            const engine::TextureData& t = fr.textures[(size_t)i];
            if (!t.rgba || t.w <= 0 || t.h <= 0)
               continue;
            MapTex* c = nullptr;
            for (auto& e : mMapCache)
               if (e.key == t.key) { c = &e; break; }
            if (!c)
            {
               const NSUInteger ch = (NSUInteger)std::max(1, t.channels);
               MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:(ch == 1 ? MTLPixelFormatR8Unorm : MTLPixelFormatRGBA8Unorm) width:(NSUInteger)t.w height:(NSUInteger)t.h mipmapped:YES];
               d.usage = MTLTextureUsageShaderRead;
               id<MTLTexture> tex = [mDev newTextureWithDescriptor:d];
               if (!tex)
                  continue;
               [tex replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)t.w, (NSUInteger)t.h) mipmapLevel:0 withBytes:t.rgba bytesPerRow:(NSUInteger)t.w * ch];
               if (!blit) blit = [cb blitCommandEncoder];
               [blit generateMipmapsForTexture:tex];
               MapTex e;
               e.key = t.key; e.tex = tex;
               double acc[3] = { 0, 0, 0 }; size_t n = 0;
               const size_t step = std::max<size_t>(1, ((size_t)t.w * t.h) / 65536);
               for (size_t k = 0; k < (size_t)t.w * t.h; k += step, n++)
               {
                  if (ch == 1)
                  {
                     const float v = ToLin(t.rgba[k] / 255.0f);
                     acc[0] += v; acc[1] += v; acc[2] += v;
                  }
                  else
                     for (int ci = 0; ci < 3; ci++)
                        acc[ci] += ToLin(t.rgba[k * 4 + ci] / 255.0f);
               }
               for (int ch = 0; ch < 3; ch++)
                  e.mean[ch] = n ? (float)(acc[ch] / n) : 1.0f;
               mMapCache.push_back(e);
               c = &mMapCache.back();
            }
            c->used = true;
            mMapSlot[i] = c->tex;
            std::memcpy(mMapMean[i], c->mean, 12);
         }
         if (blit) [blit endEncoding];
         mMapCache.erase(std::remove_if(mMapCache.begin(), mMapCache.end(), [](const MapTex& e) { return !e.used; }), mMapCache.end());
      }
      void BindMaps(id<MTLRenderCommandEncoder> e)
      {
         [e setFragmentTextures:mMapSlot withRange:NSMakeRange(10, engine::kMaxTextures)];
      }
      bool MakeGpu(const engine::MeshData& m, Gpu& g)
      {
         // An empty mesh (a 3D View item whose node gives no geometry) still gets a 4-byte buffer, never a read of null.
         static const uint32_t kZero[1] = { 0 };
         g.vb = [mDev newBufferWithBytes:m.posNormal.empty() ? (const void*)kZero : m.posNormal.data()
                                  length:std::max<size_t>(m.posNormal.size() * 4, 4) options:MTLResourceStorageModeShared];
         g.ib = [mDev newBufferWithBytes:m.indices.empty() ? (const void*)kZero : m.indices.data()
                                  length:std::max<size_t>(m.indices.size() * 4, 4) options:MTLResourceStorageModeShared];
         g.uvb = UvBuffer(m);
         g.wb = WearBuffer(m.wear, m.posNormal.size() / 6);
         g.cb = TintBuffer(m.tint, m.posNormal.size() / 6);
         g.count = (NSUInteger)m.indices.size();
         if (!m.tracePosNormal.empty() && !m.traceIndices.empty())
         {
            engine::MeshData t;
            t.posNormal = m.tracePosNormal; t.uv = m.traceUv;
            g.tvb = [mDev newBufferWithBytes:m.tracePosNormal.data() length:m.tracePosNormal.size() * 4 options:MTLResourceStorageModeShared];
            g.tib = [mDev newBufferWithBytes:m.traceIndices.data() length:m.traceIndices.size() * 4 options:MTLResourceStorageModeShared];
            g.tuvb = UvBuffer(t);
            g.twb = WearBuffer(m.traceWear, m.tracePosNormal.size() / 6);
            g.tcb = TintBuffer(m.traceTint, m.tracePosNormal.size() / 6);
            g.tcount = (NSUInteger)m.traceIndices.size();
         }
         for (int k = 0; k < 3; k++) { g.lo[k] = 1e30f; g.hi[k] = -1e30f; }
         for (size_t i = 0; i + 5 < m.posNormal.size(); i += 6)
            for (int k = 0; k < 3; k++)
            {
               g.lo[k] = std::min(g.lo[k], m.posNormal[i + k]);
               g.hi[k] = std::max(g.hi[k], m.posNormal[i + k]);
            }
         return g.vb && g.ib;
      }
      // refit: a mesh whose vertices move but whose topology holds (an animated ocean) is refitted in the frame's own
      // command buffer instead of rebuilt and waited on. That costs memory and tracing speed, so still meshes go without.
      // Still shapes ask for a tree that is quick to trace rather than quick to build (macOS 26): the same hits, found
      // in fewer steps. INFINITE_ENGINE_FASTTREE=0 builds the plain one.
      static MTLAccelerationStructureUsage StillUsage()
      {
#if defined(__MAC_26_0) && __MAC_OS_X_VERSION_MAX_ALLOWED >= __MAC_26_0
         static const bool want = [] { const char* e = std::getenv("INFINITE_ENGINE_FASTTREE"); return !e || std::atoi(e) != 0; }();
         if (@available(macOS 26.0, *))
            if (want) return MTLAccelerationStructureUsagePreferFastIntersection;
#endif
         return MTLAccelerationStructureUsageNone;
      }
      static MTLPrimitiveAccelerationStructureDescriptor* BlasDesc(const Gpu& g, bool refit)
      {
         MTLAccelerationStructureTriangleGeometryDescriptor* gd = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
         gd.vertexBuffer = g.RV(); gd.vertexStride = 24;
         gd.indexBuffer = g.RI(); gd.indexType = MTLIndexTypeUInt32;
         gd.triangleCount = g.RC() / 3;
         gd.opaque = YES;
         MTLPrimitiveAccelerationStructureDescriptor* ad = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
         ad.geometryDescriptors = @[ gd ];
         ad.usage = refit ? MTLAccelerationStructureUsageRefit : StillUsage();
         return ad;
      }
      id<MTLAccelerationStructure> BuildOneBlas(const Gpu& g)
      {
         MTLPrimitiveAccelerationStructureDescriptor* ad = BlasDesc(g, true);
         const MTLAccelerationStructureSizes sz = [mDev accelerationStructureSizesWithDescriptor:ad];
         id<MTLAccelerationStructure> as = [mDev newAccelerationStructureWithSize:sz.accelerationStructureSize];
         id<MTLBuffer> scratch = [mDev newBufferWithLength:std::max<NSUInteger>(sz.buildScratchBufferSize, 16) options:MTLResourceStorageModePrivate];
         if (!as || !scratch)
            return nil;
         id<MTLCommandBuffer> cb = [mQueue commandBuffer];
         id<MTLAccelerationStructureCommandEncoder> ae = [cb accelerationStructureCommandEncoder];
         [ae buildAccelerationStructure:as descriptor:ad scratchBuffer:scratch scratchBufferOffset:0];
         [ae endEncoding];
         [cb commit];
         WaitChecked(cb, __func__);
         return as;
      }
      id<MTLTexture> mEnvTex = nil, mEnvDummy = nil, mEnvBound = nil, mEnvCdf = nil;
      unsigned long long mEnvRev = ~0ull;
      id<MTLBuffer> mInfoBuf = nil, mEmBuf = nil;
      id<MTLRenderPipelineState> mCausPso = nil; id<MTLBuffer> mCausBuf = nil; id<MTLTexture> mCausTgt = nil; // row 4.4
      id<MTLRenderPipelineState> mBgPsoMrt = nil, mBgPsoDir = nil;
      id<MTLDepthStencilState> mDsBg = nil;
      void FillFrame(FrameU& f, const engine::Frame& fr)
      {
         FillFrameRecord(f, fr, EnsureEnv(fr), mLightAll);
         const int n = (int)std::min<size_t>(fr.lights.size(), engine::kMaxLights);
         mLightBuf = [mDev newBufferWithBytes:mLightAll.data() length:mLightAll.size() * sizeof(LightU) options:MTLResourceStorageModeShared];
         mClusters.assign(16, 0u);
         if (n > 8) engine::BuildLightClusters(fr, n, mClusters);
         mClusterBuf = [mDev newBufferWithBytes:mClusters.data() length:mClusters.size() * sizeof(uint32_t) options:MTLResourceStorageModeShared];
      }
      std::vector<LightU> mLightAll;
      std::vector<uint32_t> mClusters;
      id<MTLBuffer> mLightBuf = nil, mClusterBuf = nil;
      // A Render that feeds the upscaler (fr.keepDepth) commits without waiting; Upscale is encoded on the same queue,
      // so Metal orders it after the render, and one CPU wait at the end of Upscale covers both buffers.
      id<MTLCommandBuffer> mPendingCb = nil;
      double* mPendingMs = nullptr;
      // C6: Frame::deferWait also leaves the Upscale after it in flight (mDeferUp); both are waited here.
      id<MTLCommandBuffer> mPendingUp = nil;
      bool mDeferUp = false;
      // Waits for the deferred Render (and Upscale), reports its GPU time and errors as Render would have; true when
      // they completed.
      bool FlushPending()
      {
         bool ok = true;
         if (mPendingCb != nil)
         {
            id<MTLCommandBuffer> cb = mPendingCb;
            mPendingCb = nil;
            WaitChecked(cb, "Render");
            if (mPendingMs)
               *mPendingMs = (cb.GPUEndTime - cb.GPUStartTime) * 1000.0;
            mPendingMs = nullptr;
            ok = cb.status == MTLCommandBufferStatusCompleted;
         }
         if (mPendingUp != nil)
         {
            id<MTLCommandBuffer> cb = mPendingUp;
            mPendingUp = nil;
            WaitChecked(cb, "Upscale");
            ok = ok && cb.status == MTLCommandBufferStatusCompleted;
         }
         return ok;
      }
      bool Finish() override
      {
         @autoreleasepool
         {
            return FlushPending();
         }
      }
      bool Upscale(SharedImage& lowImg, SharedImage& outImg, float jx, float jy, bool reset) override
      {
         @autoreleasepool
         {
            return UpscaleImpl(lowImg, outImg, jx, jy, reset);
         }
      }
      bool UpscaleImpl(SharedImage& lowImg, SharedImage& outImg, float jx, float jy, bool reset)
      {
         if (@available(macOS 13.0, *))
         {
            MetalImage& lo = static_cast<MetalImage&>(lowImg);
            MetalImage& out = static_cast<MetalImage&>(outImg);
            if (!mDepth || mDepth.width != (NSUInteger)lo.Width() || mDepth.height != (NSUInteger)lo.Height())
            {
               FlushPending();
               return false;
            }
            const MTLPixelFormat cf = lo.Tex().pixelFormat, of = out.Tex().pixelFormat;
            id<MTLFXTemporalScaler> fx = (id<MTLFXTemporalScaler>)mFx;
            if (!fx || mFxW != lo.Width() || mFxH != lo.Height() || mFxOW != out.Width() || mFxOH != out.Height() || mFxFmt != cf)
            {
               mFx = nil;
               if (![MTLFXTemporalScalerDescriptor supportsDevice:mDev])
               {
                  FlushPending();
                  return false;
               }
               MTLFXTemporalScalerDescriptor* d = [MTLFXTemporalScalerDescriptor new];
               d.colorTextureFormat = cf; d.depthTextureFormat = mDepth.pixelFormat; d.motionTextureFormat = MTLPixelFormatRG16Float;
               d.outputTextureFormat = of;
               d.inputWidth = lo.Width(); d.inputHeight = lo.Height(); d.outputWidth = out.Width(); d.outputHeight = out.Height();
               fx = [d newTemporalScalerWithDevice:mDev]; mFx = fx;
               MTLTextureDescriptor* md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Float width:lo.Width() height:lo.Height() mipmapped:NO];
               md.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget; md.storageMode = MTLStorageModePrivate;
               mFxMotion = [mDev newTextureWithDescriptor:md];
               if (!fx || !mFxMotion) { mFx = nil; FlushPending(); return false; }
               mFxW = lo.Width(); mFxH = lo.Height(); mFxOW = out.Width(); mFxOH = out.Height(); mFxFmt = cf;
               reset = true;
               // The camera holds still between upscaled frames (a move resets the history), so motion stays zero.
               MTLRenderPassDescriptor* z = [MTLRenderPassDescriptor renderPassDescriptor];
               z.colorAttachments[0].texture = mFxMotion; z.colorAttachments[0].loadAction = MTLLoadActionClear;
               z.colorAttachments[0].storeAction = MTLStoreActionStore; z.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
               id<MTLCommandBuffer> zc = [mQueue commandBuffer];
               [[zc renderCommandEncoderWithDescriptor:z] endEncoding];
               [zc commit];
            }
            fx.colorTexture = lo.Tex(); fx.depthTexture = mDepth; fx.motionTexture = mFxMotion; fx.outputTexture = out.Tex();
            fx.inputContentWidth = lo.Width(); fx.inputContentHeight = lo.Height();
            fx.jitterOffsetX = jx; fx.jitterOffsetY = jy; fx.reset = reset; fx.depthReversed = NO;
            fx.motionVectorScaleX = 1.0f; fx.motionVectorScaleY = 1.0f;
            id<MTLCommandBuffer> cb = [mQueue commandBuffer];
            [fx encodeToCommandBuffer:cb];
            [cb commit];
            if (mDeferUp && mPendingCb != nil)
            {
               mPendingUp = cb; // C6: waited with the Render before it (FlushPending)
               return true;
            }
            WaitChecked(cb, __func__);
            const bool rendered = FlushPending(); // already complete: same queue, committed first
            return rendered && cb.status == MTLCommandBufferStatusCompleted;
         }
         FlushPending();
         return false;
      }

      bool Render(SharedImage& target, const engine::Frame& fr, double* gpuMs) override
      {
         @autoreleasepool
         {
            return RenderImpl(target, fr, gpuMs);
         }
      }
      bool RenderImpl(SharedImage& target, const engine::Frame& fr, double* gpuMs)
      {
         FlushPending(); // a deferred render nobody upscaled: settle it before this frame reuses its buffers
         MetalImage& img = static_cast<MetalImage&>(target);
         const MTLPixelFormat fmt = img.Half() ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm;
         FieldLib(fr);
         if (!Pipeline(fmt, PickFeatures(fr)) || !Depth(img.Width(), img.Height()) || !Targets(img.Width(), img.Height()))
            return false;

         FrameU f = {};
         FillFrame(f, fr);
         BuildRuns(fr);

         id<MTLCommandBuffer> cb = [mQueue commandBuffer];
         PrepareMaps(cb, fr);
         // Pure raster needs no ray structure; skipping it keeps a large instanced scene's raster cost raster-only.
         const bool haveTlas = (fr.rtShadows || fr.rtReflections || fr.gi) && BuildTlas(cb, fr);
         CullBatches(cb, fr, img.Width());
         const bool rt = fr.rtShadows && haveTlas;
         const bool rtRefl = fr.rtReflections && haveTlas;
         if (rt || !ShadowPass(cb, fr, f))
            EnsureShadowTex(4);
         const bool giOn = fr.gi && haveTlas;
         f.gi[0] = giOn ? 1.0f : 0.0f; f.gi[1] = fr.giStrength; f.gi[2] = (float)fr.frameIndex; f.gi[3] = (float)fr.giRays;
         f.ambient[3] = (fr.fogColor[0] + fr.fogColor[1] + fr.fogColor[2]) / 3.0f; // the fog's mean albedo (r_fs)
         f.shQ[2] = (rt ? 1.0f : 0.0f) + (rtRefl ? 2.0f : 0.0f); f.shQ[3] = fr.rayBias;
         if (rt) { f.shP[1] = 0; f.shP[0] = 0; f.shP[3] = fr.shadow.strength; }
         // RT shadows: a depth-only prepass (the shaded pass then runs once per pixel), then the half-res shadow mask
         // traced from that depth. INFINITE_ENGINE_HALFSHADOW=0 keeps the prepass and traces every pixel instead.
         static const int sHalfSh = [] { const char* e = getenv("INFINITE_ENGINE_HALFSHADOW"); return e ? atoi(e) : 1; }(); // 0 prepass only, -1 neither
         const bool prepass = rt && sHalfSh >= 0 && mDsEq && EnsureInv();
         float invVP[16];
         const bool mask = prepass && sHalfSh > 0 && mVisPso && Inv4(fr.viewProj, invVP);
         std::vector<RInstH> info = RayInfo(fr, haveTlas, [&](const engine::Instance& in, R3dMatH& m) {
            FillMatRays(in, m);
            if (in.mapAlbedo >= 0 && in.mapAlbedo < engine::kMaxTextures) // the rays see the map's mean colour
               for (int k = 0; k < 3; k++) m.base[k] *= mMapMean[in.mapAlbedo][k];
         });
         id<MTLBuffer> infoBuf = InfoBuffer(info);
         if (prepass)
         {
            MTLRenderPassDescriptor* zp = [MTLRenderPassDescriptor renderPassDescriptor];
            zp.depthAttachment.texture = mDepth;
            zp.depthAttachment.loadAction = MTLLoadActionClear;
            zp.depthAttachment.storeAction = MTLStoreActionStore;
            zp.depthAttachment.clearDepth = 1.0;
            id<MTLRenderCommandEncoder> ze = [cb renderCommandEncoderWithDescriptor:zp];
            [ze setRenderPipelineState:mPrePso];
            [ze setDepthStencilState:mDs];
            [ze setCullMode:MTLCullModeBack];
            [ze setFrontFacingWinding:MTLWindingClockwise];
            [ze setVertexBytes:&f length:sizeof(f) atIndex:1];
            [ze setVertexBuffer:mInstBuf offset:0 atIndex:10];
            [ze setVertexBuffer:mWhoBuf offset:0 atIndex:14];
            const InstU* preU = (const InstU*)mInstBuf.contents;
            for (const auto& r : mRuns)
            {
               if (SeeThrough(preU[r.first]))
                  continue;
               const Gpu& g = mMeshes[fr.instances[r.first].mesh];
               [ze setCullMode:g.Flat() ? MTLCullModeNone : MTLCullModeBack];
               [ze setVertexBuffer:g.vb offset:0 atIndex:0];
               [ze setVertexBuffer:g.uvb offset:0 atIndex:12];
               [ze setVertexBuffer:g.wb offset:0 atIndex:13];
               [ze setVertexBuffer:(g.cb ? g.cb : g.wb) offset:0 atIndex:15];
               [ze setVertexBytes:&r.at length:4 atIndex:11];
               [ze drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:g.count indexType:MTLIndexTypeUInt32 indexBuffer:g.ib
                           indexBufferOffset:0 instanceCount:r.count];
            }
            [ze endEncoding];
         }
         const bool mrt = giOn || rtRefl;
         const bool follow = mrt && fr.giFollow;
         if (follow)
         {
            if (!mNzP) mNzP = SameAs(mNz);
            if (!mNzP) return false;
            std::swap(mNz, mNzP); // mNzP: the guide of the frame the history belongs to
         }
         FollowMotion(fr, follow);
         const bool fogFollow = follow && mask && fr.fogDensity > 0.0f && mFollowed && mVisFogValid && mVisW == img.Width() && mVisH == img.Height();
         if (fogFollow)
         {
            if (!mVisFP) mVisFP = SameAs(mVisF);
            if (!mVisEP) mVisEP = SameAs(mVisE);
            if (!mVisDP) mVisDP = SameAs(mVisD);
            if (mVisFP && mVisEP && mVisDP)
            {
               std::swap(mVisF, mVisFP);
               std::swap(mVisE, mVisEP);
               std::swap(mVisD, mVisDP);
            }
         }
         // The same frame again (export warm-ups): the mask pass would trace the same rays to the same answer.
         const bool maskReuse = mask && fr.reuseShadowMask && mVisValid && mVisW == img.Width() && mVisH == img.Height();
         if (mask) f.shQ[2] += 4.0f;
         mVisValid = mask; mVisW = img.Width(); mVisH = img.Height();
         mVisFogValid = follow && mask && fr.fogDensity > 0.0f;
         if (mask && !maskReuse)
         {
            if (!mArgEnc)
               mArgEnc = [mFsFn newArgumentEncoderWithBufferIndex:3];
            if (mArgTlas != mTlas)
            {
               mArgBuf = [mDev newBufferWithLength:mArgEnc.encodedLength options:MTLResourceStorageModeShared];
               [mArgEnc setArgumentBuffer:mArgBuf offset:0];
               [mArgEnc setAccelerationStructure:mTlas atIndex:0];
               mArgTlas = mTlas;
            }
            MTLRenderPassDescriptor* vp = [MTLRenderPassDescriptor renderPassDescriptor];
            vp.colorAttachments[0].texture = mVis;
            vp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            vp.colorAttachments[0].storeAction = MTLStoreActionStore;
            vp.colorAttachments[1].texture = mVisD;
            vp.colorAttachments[1].loadAction = MTLLoadActionDontCare;
            vp.colorAttachments[1].storeAction = MTLStoreActionStore;
            vp.colorAttachments[2].texture = mVisF;
            vp.colorAttachments[2].loadAction = MTLLoadActionDontCare;
            vp.colorAttachments[2].storeAction = MTLStoreActionStore;
            vp.colorAttachments[3].texture = mVisE;
            vp.colorAttachments[3].loadAction = MTLLoadActionDontCare;
            vp.colorAttachments[3].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> ve = [cb renderCommandEncoderWithDescriptor:vp];
            struct { float invVP[16]; float info[4]; float fog[4], fogC[4], fogLo[4], fogHi[4]; float prevVP[16]; float fogHist[4]; } vu = {};
            std::memcpy(vu.invVP, invVP, 64);
            std::memcpy(vu.prevVP, fogFollow ? mLastVP : fr.viewProj, 64);
            vu.info[0] = (float)img.Width(); vu.info[1] = (float)img.Height();
            vu.fog[0] = fr.fogDensity; vu.fog[1] = fr.fogAnisotropy; vu.fog[2] = fr.fogFalloff;
            const bool fogCamMoved = std::memcmp(mLastVP, fr.viewProj, 64) != 0;
            const float fogAlpha = mLightNews == kLightNews ? 0.85f : (mLightNews > 0 || mAnyMoved || fogCamMoved) ? 0.55f : 0.15f;
            vu.fogHist[0] = (fogFollow && mVisFP && mVisEP && mVisDP) ? 1.0f : 0.0f;
            vu.fogHist[1] = fogAlpha;
            vu.fogHist[2] = fogCamMoved ? 1.0f : 0.0f;
            for (int k = 0; k < 3; k++) { vu.fogC[k] = fr.fogColor[k]; vu.fogLo[k] = fr.fogMin[k]; vu.fogHi[k] = fr.fogMax[k]; }
            [ve setRenderPipelineState:mVisPso];
            [ve setFragmentBytes:&vu length:sizeof(vu) atIndex:0];
            [ve setFragmentBytes:&f length:sizeof(f) atIndex:1];
            [ve setFragmentBuffer:mArgBuf offset:0 atIndex:3];
            [ve setFragmentBuffer:infoBuf offset:0 atIndex:4]; // row 4.2: shadow linking
            [ve setFragmentTexture:mDepth atIndex:0];
            [ve setFragmentTexture:(fogFollow && mVisFP) ? mVisFP : FogNone() atIndex:1];
            [ve setFragmentTexture:(fogFollow && mVisEP) ? mVisEP : FogNone() atIndex:2];
            [ve setFragmentTexture:(fogFollow && mVisDP) ? mVisDP : mVisD atIndex:3];
            [ve useResource:mTlas usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
            for (id<MTLAccelerationStructure> b in mBlas) [ve useResource:b usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
            UseMerged(ve);
            [ve drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [ve endEncoding];
         }
         MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
         pass.colorAttachments[0].texture = mrt ? mHdr : img.Tex();
         pass.colorAttachments[0].loadAction = MTLLoadActionClear;
         pass.colorAttachments[0].storeAction = MTLStoreActionStore;
         pass.colorAttachments[0].clearColor = mrt ? MTLClearColorMake(0, 0, 0, 0) : MTLClearColorMake(fr.clearSrgb[0], fr.clearSrgb[1], fr.clearSrgb[2], 1.0);
         if (mrt) {
         pass.colorAttachments[1].texture = mGiT;
         pass.colorAttachments[1].loadAction = MTLLoadActionClear;
         pass.colorAttachments[1].storeAction = MTLStoreActionStore;
         pass.colorAttachments[1].clearColor = MTLClearColorMake(0, 0, 0, 0);
         pass.colorAttachments[2].texture = mRefl;
         pass.colorAttachments[2].loadAction = MTLLoadActionClear;
         pass.colorAttachments[2].storeAction = MTLStoreActionStore;
         pass.colorAttachments[2].clearColor = MTLClearColorMake(0, 0, 0, 0);
         if (mrt)
         {
            pass.colorAttachments[3].texture = mNz;
            pass.colorAttachments[3].loadAction = MTLLoadActionClear;
            pass.colorAttachments[3].storeAction = MTLStoreActionStore;
            pass.colorAttachments[3].clearColor = MTLClearColorMake(0, 0, 0, 0);
            pass.colorAttachments[4].texture = mId;
            pass.colorAttachments[4].loadAction = MTLLoadActionClear;
            pass.colorAttachments[4].storeAction = follow ? MTLStoreActionStore : MTLStoreActionDontCare;
            pass.colorAttachments[4].clearColor = MTLClearColorMake(0, 0, 0, 0);
         }
         }
         pass.depthAttachment.texture = mDepth;
         pass.depthAttachment.loadAction = prepass ? MTLLoadActionLoad : MTLLoadActionClear;
         pass.depthAttachment.storeAction = (fr.dofAperture > 0.0f || fr.keepDepth) ? MTLStoreActionStore : MTLStoreActionDontCare; // the DOF pass reads it
         pass.depthAttachment.clearDepth = 1.0;
         id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
         [enc setFragmentTexture:mShadowTex atIndex:0];
         if (haveTlas)
         {
            if (mArgTlas != mTlas)
            {
               if (!mArgEnc)
                  mArgEnc = [mFsFn newArgumentEncoderWithBufferIndex:3];
               mArgBuf = [mDev newBufferWithLength:mArgEnc.encodedLength options:MTLResourceStorageModeShared];
               [mArgEnc setArgumentBuffer:mArgBuf offset:0];
               [mArgEnc setAccelerationStructure:mTlas atIndex:0];
               mArgTlas = mTlas;
            }
            [enc setFragmentBuffer:mArgBuf offset:0 atIndex:3];
            [enc useResource:mTlas usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
            for (const Gpu& g : mMeshes)
            {
               [enc useResource:g.RV() usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               [enc useResource:g.RI() usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               if (g.RU()) [enc useResource:g.RU() usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               if (g.RW()) [enc useResource:g.RW() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RT()) [enc useResource:g.RT() usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
            }
            for (id<MTLAccelerationStructure> b in mBlas)
               [enc useResource:b usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
            UseMerged(enc);
         }
         [enc setRenderPipelineState:mrt ? mPso : mPsoDir];
         [enc setDepthStencilState:mDs];
         [enc setCullMode:MTLCullModeBack];
         [enc setFrontFacingWinding:MTLWindingClockwise]; // GL counter-clockwise, mirrored by the y flip
         [enc setVertexBytes:&f length:sizeof(f) atIndex:1];
         [enc setFragmentBytes:&f length:sizeof(f) atIndex:1];
         [enc setFragmentBuffer:mLightBuf offset:0 atIndex:6];
         [enc setFragmentBuffer:mClusterBuf offset:0 atIndex:7];
         [enc setFragmentBuffer:infoBuf offset:0 atIndex:4];
         [enc setFragmentTexture:mEnvBound atIndex:9];
         BindMaps(enc);
         [enc setFragmentTexture:mVis atIndex:7];
         [enc setFragmentTexture:mVisD atIndex:8];
         [enc setFragmentTexture:(mask && fr.fogDensity > 0.0f) ? mVisF : FogNone() atIndex:6]; // row 5.4: 1x1 = no fog
         [enc setFragmentTexture:(mask && fr.fogDensity > 0.0f) ? mVisE : FogNone() atIndex:80];
         const bool envBg = fr.envBackground && (int(f.envm[0]) & 2) != 0, fogBg = !envBg && mask && fr.fogDensity > 0.0f;
         if ((envBg || fogBg) && mBgPsoMrt && mBgPsoDir)
         {
            struct { float invVP[16]; float p[4]; float clr[4]; } bu = {};
            if (Inv4(fr.viewProj, bu.invVP))
            {
               bu.p[0] = (float)img.Width(); bu.p[1] = (float)img.Height(); bu.p[2] = mrt ? 1.0f : 0.0f; bu.p[3] = fogBg ? 1.0f : 0.0f;
               Lin3(fr.clearSrgb, bu.clr);
               [enc setRenderPipelineState:mrt ? mBgPsoMrt : mBgPsoDir];
               [enc setDepthStencilState:mDsBg];
               [enc setCullMode:MTLCullModeNone];   // the full-screen triangle winds as a back face here
               [enc setFragmentBytes:&bu length:sizeof(bu) atIndex:0];
               [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
               [enc setCullMode:MTLCullModeBack];
               [enc setRenderPipelineState:mrt ? mPso : mPsoDir];
               [enc setDepthStencilState:mDs];
            }
         }
         [enc setRenderPipelineState:prepass ? (mrt ? mPsoRunInv : mPsoRunDirInv) : (mrt ? mPsoRun : (!haveTlas && mPsoRunDirLite ? mPsoRunDirLite : mPsoRunDir))];
         [enc setVertexBuffer:mInstBuf offset:0 atIndex:10];
         [enc setVertexBuffer:mWhoBuf offset:0 atIndex:14];
         if (prepass) [enc setDepthStencilState:mDsEq];
         const InstU* runU = (const InstU*)mInstBuf.contents;
         auto drawRun = [&](const Run& r)
         {
            const Gpu& g = mMeshes[fr.instances[r.first].mesh];
            [enc setCullMode:g.Flat() ? MTLCullModeNone : MTLCullModeBack];
            [enc setFragmentBytes:&runU[r.first] length:sizeof(InstU) atIndex:2];   // the run's material
            [enc setVertexBuffer:g.vb offset:0 atIndex:0];
            [enc setVertexBuffer:g.uvb offset:0 atIndex:12];
            [enc setVertexBuffer:g.wb offset:0 atIndex:13];
               [enc setVertexBuffer:(g.cb ? g.cb : g.wb) offset:0 atIndex:15];
            [enc setVertexBytes:&r.at length:4 atIndex:11];
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:g.count indexType:MTLIndexTypeUInt32 indexBuffer:g.ib
                         indexBufferOffset:0 instanceCount:r.count];
         };
         for (const auto& r : mRuns)
            if (!prepass || !SeeThrough(runU[r.first]))
               drawRun(r);
         if (prepass)
         {
            // See-through runs were left out of the prepass: drawn after it with the plain depth test.
            [enc setRenderPipelineState:mrt ? mPsoRun : mPsoRunDir];
            [enc setDepthStencilState:mDs];
            for (const auto& r : mRuns)
               if (SeeThrough(runU[r.first]))
                  drawRun(r);
         }
         [enc setRenderPipelineState:mrt ? mPso : mPsoDir];
         [enc setDepthStencilState:mDs];
         [enc setCullMode:MTLCullModeBack];
         for (size_t bi = 0; bi < fr.batches.size() && bi < mBatchGpu.size(); bi++)
         {
            const engine::InstanceBatch& b = fr.batches[bi];
            BatchGpu& bg = mBatchGpu[bi];
            if (b.mesh < 0 || b.mesh >= (int)mMeshes.size() || b.Count() == 0 || !bg.models)
               continue;
            InstU u = {};
            Lin3x(b.baseSrgb, u.mat.base);
            u.mat.metallic = b.metallic; u.mat.roughness = b.roughness;
            [enc setFragmentBytes:&u length:sizeof(u) atIndex:2];
            [enc setVertexBuffer:bg.models offset:0 atIndex:5];
            const Gpu& g = mMeshes[b.mesh];
            [enc setRenderPipelineState:mrt ? mPsoBatchMrt : mPsoBatch];
            [enc setVertexBuffer:g.vb offset:0 atIndex:0];
            [enc setVertexBuffer:bg.visMesh offset:0 atIndex:6];
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexType:MTLIndexTypeUInt32 indexBuffer:g.ib indexBufferOffset:0 indirectBuffer:bg.argsMesh indirectBufferOffset:0];
            [enc setRenderPipelineState:mrt ? mPsoPtMrt : mPsoPt];
            [enc setVertexBuffer:bg.visPt offset:0 atIndex:6];
            {
               const float rd = std::sqrt(std::max(g.lo[0]*g.lo[0], g.hi[0]*g.hi[0]) + std::max(g.lo[1]*g.lo[1], g.hi[1]*g.hi[1]) + std::max(g.lo[2]*g.lo[2], g.hi[2]*g.hi[2]));
               const float k = rd * std::sqrt(fr.viewProj[0]*fr.viewProj[0] + fr.viewProj[4]*fr.viewProj[4] + fr.viewProj[8]*fr.viewProj[8]) * (float)img.Width();
               [enc setVertexBytes:&k length:4 atIndex:7];
            }
            [enc drawPrimitives:MTLPrimitiveTypePoint indirectBuffer:bg.argsPt indirectBufferOffset:0];
         }
         [enc endEncoding];
         if (!mrt) { mHistValid = false; mRValid = false; mFollowed = false; }
         else
         {
            const bool moved = std::memcmp(mLastVP, fr.viewProj, 64) != 0;
            struct PrevC { float vp[16]; float eye[4]; } pv = {};
            const bool camKnown = follow && mFollowed && mHistValid; // else today's look-up: the current camera and guide
            std::memcpy(pv.vp, camKnown ? mLastVP : fr.viewProj, 64);
            std::memcpy(pv.eye, camKnown ? mLastEye : f.eye, 16);
            std::memcpy(mLastVP, fr.viewProj, 64);
            std::memcpy(mLastEye, f.eye, 16);
            const int prev = mHistCur, cur = 1 - mHistCur;
            const float offX = (float)(fr.frameIndex & 1u), offY = (float)((fr.frameIndex >> 1) & 1u);
            float inv[16];
            if (mTrPso && Inv4(fr.viewProj, inv))
            {
               // half-res trace: GI + reflection rays, one full-res pixel of every 2x2 per frame
               MTLRenderPassDescriptor* tp = [MTLRenderPassDescriptor renderPassDescriptor];
               for (int k = 0; k < 2; k++)
               {
                  tp.colorAttachments[k].texture = mTr[k];
                  tp.colorAttachments[k].loadAction = MTLLoadActionDontCare;
                  tp.colorAttachments[k].storeAction = MTLStoreActionStore;
               }
               id<MTLRenderCommandEncoder> te = [cb renderCommandEncoderWithDescriptor:tp];
               struct { float invVP[16]; float info[4]; float hist[4]; PrevC pv; } tu = {};
               tu.pv = pv;
               std::memcpy(tu.invVP, inv, 64);
               tu.info[0] = offX; tu.info[1] = offY; tu.info[2] = (float)img.Width(); tu.info[3] = (float)img.Height();
               tu.hist[0] = (mHistValid && giOn) ? 1.0f : 0.0f;
               const bool remember = follow && giOn && mWlPso;
               tu.hist[1] = remember ? 1.0f : 0.0f; tu.hist[2] = mLightNews > 0 ? 1.0f : 0.0f;
               LightMemory(remember);
               [te setFragmentBuffer:mWlBuf offset:0 atIndex:2];
               [te setRenderPipelineState:mTrPso];
               [te setFragmentTextures:mMapSlot withRange:NSMakeRange(10, engine::kMaxTextures)]; // row 2.4: field images at a traced hit
               [te setFragmentBytes:&tu length:sizeof(tu) atIndex:0];
               [te setFragmentBytes:&f length:sizeof(f) atIndex:1];
               [te setFragmentBuffer:mArgBuf offset:0 atIndex:3];
               [te setFragmentBuffer:infoBuf offset:0 atIndex:4];
               [te setFragmentTexture:mEnvBound atIndex:9];
               [te setFragmentTexture:mNz atIndex:0];
               [te setFragmentTexture:mGiT atIndex:1];
               [te setFragmentTexture:mRefl atIndex:2];
               [te setFragmentTexture:mHist[prev] atIndex:3];
               [te setFragmentTexture:camKnown ? mNzP : mNz atIndex:4];
               [te useResource:mTlas usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               for (const Gpu& g : mMeshes) { [te useResource:g.RV() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; [te useResource:g.RI() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RU()) [te useResource:g.RU() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RW()) [te useResource:g.RW() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RT()) [te useResource:g.RT() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; }
               for (id<MTLAccelerationStructure> b in mBlas) [te useResource:b usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               UseMerged(te);
               [te drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
               [te endEncoding];
               if (remember)
               {
                  id<MTLComputeCommandEncoder> we = [cb computeCommandEncoder];
                  const uint32_t wu[4] = { (uint32_t)fr.frameIndex, mLightNews > 0 || mAnyMoved ? kWlQuick : kWlCalm, kWlKeep, mLightNews == kLightNews ? 1u : 0u };
                  [we setComputePipelineState:mWlPso];
                  [we setBuffer:mWlBuf offset:0 atIndex:0];
                  [we setBytes:wu length:sizeof(wu) atIndex:1];
                  [we dispatchThreads:MTLSizeMake(kWlSlots, 1, 1) threadsPerThreadgroup:MTLSizeMake(mWlPso.threadExecutionWidth, 1, 1)];
                  [we endEncoding];
               }
            }
            MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = img.Tex();
            rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[1].texture = mHist[cur];
            rp.colorAttachments[1].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[1].storeAction = MTLStoreActionStore;
            rp.colorAttachments[2].texture = mRHist[cur];
            rp.colorAttachments[2].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[2].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
            float ru[12] = { moved && !camKnown ? 0.6f : fr.giBlend, (float)fr.tonemap, mHistValid ? 1.0f : 0.0f, moved && !camKnown ? 0.7f : 0.12f, 0, 0, 0, 0, offX, offY, giOn ? 1.0f : 0.0f,
                             (int(f.envm[0]) & 2) != 0 ? 1.0f : 0.0f };
            Lin3(fr.clearSrgb, ru + 4); // clear colour is stored sRGB-encoded in the target, so undo Lin3
            for (int i = 0; i < 3; i++) ru[4 + i] = fr.clearSrgb[i];
            ru[7] = mRValid ? 1.0f : 0.0f;
            struct { float invVP[16]; PrevC pv; float eye[4]; float fl[4]; } mu = {};
            const bool canFollow = camKnown && Inv4(fr.viewProj, mu.invVP);
            mu.pv = pv; std::memcpy(mu.eye, f.eye, 16);
            mu.fl[0] = canFollow ? 1.0f : 0.0f; mu.fl[1] = moved ? 1.0f : 0.0f; mu.fl[2] = mAnyMoved ? 1.0f : 0.0f; mu.fl[3] = mLightNews > 0 ? 1.0f : 0.0f;
            [re setFragmentBytes:&mu length:sizeof(mu) atIndex:1];
            [re setFragmentBuffer:mToPrev offset:0 atIndex:2];
            [re setFragmentTexture:camKnown ? mNzP : mNz atIndex:8];
            [re setFragmentTexture:mId atIndex:9];
            [re setRenderPipelineState:mResPso];
            [re setFragmentBytes:ru length:sizeof(ru) atIndex:0];
            [re setFragmentTexture:mHdr atIndex:0];
            [re setFragmentTexture:mGiT atIndex:1];
            [re setFragmentTexture:mHist[prev] atIndex:2];
            [re setFragmentTexture:mRefl atIndex:3];
            [re setFragmentTexture:mRHist[prev] atIndex:4];
            [re setFragmentTexture:mTr[0] atIndex:5];
            [re setFragmentTexture:mTr[1] atIndex:6];
            [re setFragmentTexture:mNz atIndex:7];
            [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [re endEncoding];
            if (giOn && fr.giDenoise > 0 && mAtPso && mCompPso)
            {
               // a-trous: history -> At0 -> At1 -> ...; the first filtered pass becomes next frame's history
               id<MTLTexture> src = mHist[cur];
               for (int it = 0; it < fr.giDenoise; it++)
               {
                  id<MTLTexture> dst = mAt[it & 1];
                  MTLRenderPassDescriptor* ap = [MTLRenderPassDescriptor renderPassDescriptor];
                  ap.colorAttachments[0].texture = dst;
                  ap.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                  ap.colorAttachments[0].storeAction = MTLStoreActionStore;
                  id<MTLRenderCommandEncoder> ae = [cb renderCommandEncoderWithDescriptor:ap];
                  const float au[4] = { (float)(1 << it), canFollow ? 4.0f / (float)(1 << it) : 0.0f, 0, 0 };
                  [ae setRenderPipelineState:mAtPso];
                  [ae setFragmentBytes:au length:sizeof(au) atIndex:0];
                  [ae setFragmentTexture:src atIndex:0];
                  [ae setFragmentTexture:mNz atIndex:1];
                  [ae setFragmentTexture:mRHist[cur] atIndex:2];
                  [ae drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                  [ae endEncoding];
                  if (it == 0)
                  {
                     id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
                     [be copyFromTexture:dst toTexture:mHist[cur]];
                     [be endEncoding];
                  }
                  src = dst;
               }
               MTLRenderPassDescriptor* cp = [MTLRenderPassDescriptor renderPassDescriptor];
               cp.colorAttachments[0].texture = img.Tex();
               cp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
               cp.colorAttachments[0].storeAction = MTLStoreActionStore;
               id<MTLRenderCommandEncoder> ce = [cb renderCommandEncoderWithDescriptor:cp];
               float cu[8] = { 0, (float)fr.tonemap, (int(f.envm[0]) & 2) != 0 ? 1.0f : 0.0f, 0, fr.clearSrgb[0], fr.clearSrgb[1], fr.clearSrgb[2], 0 };
               [ce setRenderPipelineState:mCompPso];
               [ce setFragmentBytes:cu length:sizeof(cu) atIndex:0];
               [ce setFragmentTexture:mHdr atIndex:0];
               [ce setFragmentTexture:src atIndex:1];
               [ce setFragmentTexture:mRHist[cur] atIndex:2];
               [ce setFragmentTexture:mGiT atIndex:3];
               [ce setFragmentTexture:mRefl atIndex:4];
               [ce drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
               [ce endEncoding];
            }
            mHistCur = cur; mHistValid = giOn; mRValid = true; mFollowed = follow;
         }
         DepthOfField(cb, img, fr, fmt);
         Bloom(cb, img, fr, fmt);
         [cb commit];
         mDeferUp = fr.deferWait;
         if (fr.keepDepth || fr.deferWait)
         {
            mPendingCb = cb; // waited by the Upscale that follows, or (deferWait) by the next call (FlushPending)
            mPendingMs = gpuMs;
            return true;
         }
         WaitChecked(cb, __func__);
         if (gpuMs)
            *gpuMs = (cb.GPUEndTime - cb.GPUStartTime) * 1000.0;
         return cb.status == MTLCommandBufferStatusCompleted;
      }

      // Live depth of field on the finished picture (dof_fs): copy it, then blur the copy back into it by depth.
      void DepthOfField(id<MTLCommandBuffer> cb, MetalImage& img, const engine::Frame& fr, MTLPixelFormat fmt)
      {
         float inv[16];
         if (fr.dofAperture <= 0.0f || !Inv4(fr.viewProj, inv))
            return;
         if (!mDofPso || mDofFmt != fmt)
         {
            MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
            d.fragmentFunction = [mLib newFunctionWithName:@"dof_fs"];
            d.colorAttachments[0].pixelFormat = fmt;
            NSError* err = nil;
            mDofPso = [mDev newRenderPipelineStateWithDescriptor:d error:&err];
            mDofFmt = fmt;
            if (!mDofPso) { EngineFail(@"dof pipeline", err); return; }
         }
         const int w = img.Width(), h = img.Height();
         if (!mDofSrc || (int)mDofSrc.width != w || (int)mDofSrc.height != h || mDofSrc.pixelFormat != fmt)
         {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead; d.storageMode = MTLStorageModePrivate;
            mDofSrc = [mDev newTextureWithDescriptor:d];
            if (!mDofSrc) return;
         }
         id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
         [be copyFromTexture:img.Tex() toTexture:mDofSrc];
         [be endEncoding];
         MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
         rp.colorAttachments[0].texture = img.Tex();
         rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
         rp.colorAttachments[0].storeAction = MTLStoreActionStore;
         id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
         struct { float invVP[16]; float info[4]; float lens[4]; float eye[4]; } u;
         std::memcpy(u.invVP, inv, 64);
         u.info[0] = (float)w; u.info[1] = (float)h; u.info[2] = fr.dofAperture * 12.0f * (float)h / 1080.0f; // 24 px is the circle's diameter
         u.info[3] = std::max(2.0f, 0.03f * (float)h);
         u.lens[0] = fr.focusDist; u.lens[1] = fr.bokeh[0]; u.lens[2] = fr.bokeh[1]; u.lens[3] = fr.bokeh[2];
         u.eye[0] = fr.eye[0]; u.eye[1] = fr.eye[1]; u.eye[2] = fr.eye[2]; u.eye[3] = 0.0f;
         [e setRenderPipelineState:mDofPso];
         [e setFragmentBytes:&u length:sizeof(u) atIndex:0];
         [e setFragmentTexture:mDofSrc atIndex:0];
         [e setFragmentTexture:mDepth atIndex:1];
         [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
         [e endEncoding];
      }
      // Row 6.3: bloom on the finished picture (bl_*_fs). Skipped at 0, so the picture is then untouched.
      void Bloom(id<MTLCommandBuffer> cb, MetalImage& img, const engine::Frame& fr, MTLPixelFormat fmt)
      {
         if (fr.bloom <= 0.0f) return;
         const int w = img.Width(), h = img.Height();
         auto pso = [&](__strong id<MTLRenderPipelineState>& p, NSString* fn, MTLPixelFormat pf) {
            if (p && p.label && [p.label isEqualToString:[NSString stringWithFormat:@"%@%d", fn, (int)pf]]) return true;
            MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
            d.fragmentFunction = [mLib newFunctionWithName:fn];
            d.colorAttachments[0].pixelFormat = pf;
            d.label = [NSString stringWithFormat:@"%@%d", fn, (int)pf];
            NSError* err = nil;
            p = [mDev newRenderPipelineStateWithDescriptor:d error:&err];
            if (!p) EngineFail(@"bloom pipeline", err);
            return p != nil;
         };
         if (!pso(mBlPre, @"bl_pre_fs", MTLPixelFormatRGBA16Float) || !pso(mBlDown, @"bl_down_fs", MTLPixelFormatRGBA16Float) ||
             !pso(mBlUp, @"bl_up_fs", MTLPixelFormatRGBA16Float) || !pso(mBlComp, @"bl_comp_fs", fmt))
            return;
         auto tex = [&](__strong id<MTLTexture>& t, int tw, int th, MTLPixelFormat pf, MTLTextureUsage use) {
            if (t && (int)t.width == tw && (int)t.height == th && t.pixelFormat == pf) return true;
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:pf width:tw height:th mipmapped:NO];
            d.usage = use; d.storageMode = MTLStorageModePrivate;
            t = [mDev newTextureWithDescriptor:d];
            return t != nil;
         };
         const MTLTextureUsage rt = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
         int levels = 0, lw = w, lh = h;
         while (levels < kBlLevels && std::min(lw, lh) >= 16)
         {
            lw = std::max(1, lw / 2); lh = std::max(1, lh / 2);
            if (!tex(mBlDn[levels], lw, lh, MTLPixelFormatRGBA16Float, rt) || !tex(mBlUpT[levels], lw, lh, MTLPixelFormatRGBA16Float, rt)) return;
            levels++;
         }
         if (levels == 0 || !tex(mBlSrc, w, h, fmt, MTLTextureUsageShaderRead)) return;
         id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
         [be copyFromTexture:img.Tex() toTexture:mBlSrc];
         [be endEncoding];
         auto pass = [&](id<MTLTexture> dst, id<MTLRenderPipelineState> p, id<MTLTexture> t0, id<MTLTexture> t1, const float* up) {
            MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = dst;
            rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
            [e setRenderPipelineState:p];
            [e setFragmentBytes:up length:16 atIndex:0];
            [e setFragmentTexture:t0 atIndex:0];
            [e setFragmentTexture:t1 atIndex:1];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [e endEncoding];
         };
         const float thr = std::clamp(fr.bloomThreshold, 0.5f, 8.0f);
         float u[4] = { 1.0f / (float)w, 1.0f / (float)h, thr, 0.0f };
         pass(mBlDn[0], mBlPre, mBlSrc, mBlDn[0], u);
         for (int i = 1; i < levels; i++)
         {
            const float ud[4] = { 1.0f / (float)mBlDn[i - 1].width, 1.0f / (float)mBlDn[i - 1].height, 0.0f, 0.0f };
            pass(mBlDn[i], mBlDown, mBlDn[i - 1], mBlDn[i], ud);
         }
         // Radius 0 keeps the finest level (a tight glow), 1 lets the widest through (Render 3D's GL bloom).
         const float mixAmt = 0.15f + 0.8f * std::clamp(fr.bloomRadius, 0.0f, 1.0f);
         id<MTLTexture> below = mBlDn[levels - 1];
         for (int i = levels - 2; i >= 0; i--)
         {
            const float uu[4] = { 1.0f / (float)below.width, 1.0f / (float)below.height, 0.0f, mixAmt };
            pass(mBlUpT[i], mBlUp, below, mBlDn[i], uu);
            below = mBlUpT[i];
         }
         const float uc[4] = { 1.0f / (float)w, 1.0f / (float)h, 0.0f, std::clamp(fr.bloom, 0.0f, 1.0f) };
         pass(img.Tex(), mBlComp, mBlSrc, below, uc);
      }
      static constexpr int kBlLevels = 6;
      id<MTLRenderPipelineState> mBlPre = nil, mBlDown = nil, mBlUp = nil, mBlComp = nil;
      id<MTLTexture> mBlDn[kBlLevels] = {}, mBlUpT[kBlLevels] = {}, mBlSrc = nil;
      bool PathTrace(SharedImage& target, const engine::Frame& fr, int spp, int bounces, bool reset, double* gpuMs) override
      {
         @autoreleasepool
         {
            return PathTraceImpl(target, fr, spp, bounces, reset, gpuMs);
         }
      }
      bool PathTraceImpl(SharedImage& target, const engine::Frame& fr, int spp, int bounces, bool reset, double* gpuMs)
      {
         FlushPending();
         MetalImage& img = static_cast<MetalImage&>(target);
         const MTLPixelFormat fmt = img.Half() ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm;
         static const bool sProf = getenv("INFINITE_ENGINE_PROF") != nullptr;
         auto tLast = std::chrono::steady_clock::now();
         auto stage = [&](const char* what) { // where a pass waits before its first ray
            const auto now = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(now - std::exchange(tLast, now)).count();
            if (sProf && ms > 50.0) std::fprintf(stderr, "ENGINE_PROF stage %s ms=%.0f gpu_mb=%.0f\n", what, ms, mDev.currentAllocatedSize / 1048576.0);
         };
         FieldLib(fr);
         stage("material program");
         auto fail = [&](const char* why) { if (sProf) std::fprintf(stderr, "ENGINE_PROF pathtrace failed: %s\n", why); return false; };
         if (!Pipeline(fmt)) return fail("pipeline");
         stage("live shader");
         if (!PtPipeline(fmt, fr)) return fail("pt pipeline");
         stage("path shader");
         if (!PtTargets(img.Width(), img.Height())) return fail("pt targets");
         FrameU f = {};
         FillFrame(f, fr);
         f.shQ[3] = fr.rayBias;
         f.shP[3] = fr.shadow.strength; // the live picture's shadow strength, so settling keeps the same shadows
         float inv[16];
         if (!Inv4(fr.viewProj, inv))
            return fail("camera");
         if (reset) { mPtN = 0; mPtNoise = -1.0f; }
         id<MTLCommandBuffer> cb = [mQueue commandBuffer];
         PrepareMaps(cb, fr);
         if (!BuildTlas(cb, fr, spp >= 8 || fr.settleMid))
            return fail("tlas"); // also on --frame's first cooks, before the meshes have loaded
         stage("ray tree");
         HoldResident();
         if (mArgTlas != mTlas)
         {
            if (!mArgEnc) mArgEnc = [mFsFn newArgumentEncoderWithBufferIndex:3];
            mArgBuf = [mDev newBufferWithLength:mArgEnc.encodedLength options:MTLResourceStorageModeShared];
            [mArgEnc setArgumentBuffer:mArgBuf offset:0];
            [mArgEnc setAccelerationStructure:mTlas atIndex:0];
            mArgTlas = mTlas;
         }
         std::vector<RInstH> info = RayInfo(fr, true, [&](const engine::Instance& in, R3dMatH& m) { FillMat(in, m); });
         std::vector<int> entOf(fr.instances.size(), -1);
         for (size_t e = 0; e < mTlasSrc.size(); e++)
            if (mTlasSrc[e] >= 0) entOf[(size_t)mTlasSrc[e]] = (int)e;
         for (RInstH& o : info) o.mat.emTri = -1.0f;
         // Emissive triangles in world space for next-event estimation, chosen by power (luminance * area). The
         // instance's em[3] points at its first triangle; primitive_id indexes from there. Capped so a huge glowing
         // mesh does not stall the frame (past the cap it is still found by bounces).
         struct EmTriH { float p0[4], e1[4], e2[4], em[4]; };
         std::vector<EmTriH> ems;
         double emTotal = 0.0;
         for (size_t i = 0; i < fr.instances.size(); i++)
         {
            const engine::Instance& in = fr.instances[i];
            if (entOf[i] < 0)
               continue;
            const float lum = 0.2126f * in.emission[0] + 0.7152f * in.emission[1] + 0.0722f * in.emission[2];
            if (lum <= 0.0f || in.mesh < 0 || in.mesh >= (int)mMeshes.size())
               continue;
            const Gpu& g = mMeshes[in.mesh];
            const size_t tris = g.count / 3;
            if (tris == 0 || ems.size() + tris > 65536)
               continue;
            info[(size_t)entOf[i]].mat.emTri = (float)ems.size();
            const float* vb = (const float*)g.vb.contents;
            const uint32_t* ib = (const uint32_t*)g.ib.contents;
            const float* m = in.model;
            auto world = [&](uint32_t v, float* o) {
               const float* a = vb + (size_t)v * 6;
               for (int k = 0; k < 3; k++) o[k] = m[k] * a[0] + m[4 + k] * a[1] + m[8 + k] * a[2] + m[12 + k];
            };
            for (size_t t = 0; t < tris; t++)
            {
               EmTriH e = {};
               float a[3], b[3], c[3];
               world(ib[t * 3], a); world(ib[t * 3 + 1], b); world(ib[t * 3 + 2], c);
               for (int k = 0; k < 3; k++) { e.p0[k] = a[k]; e.e1[k] = b[k] - a[k]; e.e2[k] = c[k] - a[k]; e.em[k] = in.emission[k]; }
               const float cx = e.e1[1] * e.e2[2] - e.e1[2] * e.e2[1], cy = e.e1[2] * e.e2[0] - e.e1[0] * e.e2[2], cz = e.e1[0] * e.e2[1] - e.e1[1] * e.e2[0];
               const float area = 0.5f * std::sqrt(cx * cx + cy * cy + cz * cz);
               e.e2[3] = area;
               emTotal += (double)area * lum;
               e.p0[3] = (float)emTotal; // cumulative, normalised below
               ems.push_back(e);
            }
         }
         if (emTotal > 0.0)
            for (size_t k = 0; k < ems.size(); k++)
            {
               const double prevC = k == 0 ? 0.0 : ems[k - 1].p0[3] * emTotal; // ems[k-1] already normalised
               const double pw = (double)ems[k].p0[3] - prevC;
               ems[k].p0[3] = (float)(ems[k].p0[3] / emTotal);
               ems[k].e1[3] = ems[k].e2[3] > 0.0f ? (float)(pw / emTotal / ems[k].e2[3]) : 0.0f;
            }
         else
            ems.clear();
         if (!ems.empty()) ems.back().p0[3] = 1.0f;
         int analytic = 0;
         for (const engine::Light& l : fr.lights) analytic += l.type != engine::LightType::Ambient ? 1 : 0;
         const float pEm = ems.empty() ? 0.0f : (analytic > 0 ? 0.5f : 1.0f);
         const NSUInteger emLen = std::max<NSUInteger>(ems.size() * sizeof(EmTriH), 64);
         if (!mEmBuf || mEmBuf.length < emLen)
            mEmBuf = [mDev newBufferWithLength:emLen * 2 options:MTLResourceStorageModeShared];
         if (!ems.empty()) std::memcpy(mEmBuf.contents, ems.data(), ems.size() * sizeof(EmTriH));
         id<MTLBuffer> infoBuf = InfoBuffer(info);
         // Row 4.4: caustics. The glass's world bounds (every instance with transmission) aim the photons and size
         // the grid's cell; no glass, no photon pass.
         float cLo[3] = { 1e30f, 1e30f, 1e30f }, cHi[3] = { -1e30f, -1e30f, -1e30f };
         bool glass = false;
         for (const engine::Instance& in : fr.instances)
         {
            if (in.transmission <= 0.0f || in.mesh < 0 || in.mesh >= (int)mMeshes.size())
               continue;
            const Gpu& g = mMeshes[in.mesh];
            for (int k = 0; k < 8; k++)
            {
               const float c[3] = { (k & 1) ? g.hi[0] : g.lo[0], (k & 2) ? g.hi[1] : g.lo[1], (k & 4) ? g.hi[2] : g.lo[2] };
               for (int a = 0; a < 3; a++)
               {
                  const float w = in.model[a] * c[0] + in.model[4 + a] * c[1] + in.model[8 + a] * c[2] + in.model[12 + a];
                  cLo[a] = std::min(cLo[a], w); cHi[a] = std::max(cHi[a], w);
               }
            }
            glass = true;
         }
         const bool caus = glass && fr.caustics && f.fld[1] > 0.5f && CausPipeline();
         float cU[8] = {};
         if (caus)
         {
            float rad = 0.0f;
            for (int a = 0; a < 3; a++) { cU[a] = 0.5f * (cLo[a] + cHi[a]); rad += (cHi[a] - cLo[a]) * (cHi[a] - cLo[a]); }
            cU[3] = 0.5f * std::sqrt(rad) * 1.02f;
            cU[4] = cU[3] / 48.0f;
            // Glass bigger than its distance from the eye (a sea overhead) would get metre-wide cells whose 4h bins
            // reach through a roof to the floor below: there the view sets the size, 2 % of the way to the glass.
            float gap = 0.0f;
            for (int a = 0; a < 3; a++) { const float g = std::max({ cLo[a] - fr.eye[a], fr.eye[a] - cHi[a], 0.0f }); gap += g * g; }
            if (gap > 0.0f) cU[4] = std::max(std::min(cU[4], 0.02f * std::sqrt(gap)), cU[3] / 2048.0f);
            cU[5] = (float)(kCausSide * kCausSide); cU[7] = f.fld[1];
         }
         // The GPU finishes one job before it draws the desktop, so a settle pass goes out in small ones: scissored
         // tiles sized from the last one's time to stay near kJobMs. Same rays, same picture. A job takes as long as its
         // slowest path however few pixels it has, so jobs never go below kJobMinPx, and two queues take turns: the next
         // job starts while the last one's slow tiles finish (one queue runs its passes one after another).
         // INFINITE_ENGINE_JOBMS sets the target; 0 sends each pass whole.
         static const double kJobMs = [] { const char* e = getenv("INFINITE_ENGINE_JOBMS"); return e ? std::atof(e) : 25.0; }();
         static const double kJobMinPx = 8192.0;
         if (!mPtQueue) mPtQueue = [mDev newCommandQueue];
         double gpuSum = 0.0, longest = 0.0, lastEnd = 0.0; int jobs = 0; bool ok = true;
         std::deque<std::pair<id<MTLCommandBuffer>, double>> flight; // and the pixels each one traces (0: no tile)
         auto finish = [&](size_t left) { // waits for the oldest jobs until only `left` are in flight
            while (flight.size() > left)
            {
               id<MTLCommandBuffer> b = flight.front().first; const double px = flight.front().second;
               flight.pop_front();
               WaitChecked(b, "PathTrace");
               ok = ok && b.status == MTLCommandBufferStatusCompleted;
               const double ms = std::max(0.0, b.GPUEndTime - std::max(b.GPUStartTime, lastEnd)) * 1000.0;
               lastEnd = std::max(lastEnd, b.GPUEndTime);
               gpuSum += ms; longest = std::max(longest, ms); jobs++;
               if (px > 0.0 && kJobMs > 0.0) // half the old guess, half what this job's own pace suggests, capped to avoid long single stalls
                  mPtJobPx = std::clamp(0.5 * mPtJobPx + 0.5 * px * std::clamp(kJobMs / std::max(ms, 0.2), 0.5, 2.0), kJobMinPx, (double)img.Width() * 64.0);
            }
         };
         auto send = [&](id<MTLCommandBuffer> b, double px) { [b commit]; flight.push_back({ b, px }); finish(1); };
         auto run = [&](id<MTLCommandBuffer> b) { [b commit]; flight.push_back({ b, 0.0 }); finish(0); };
         run(cb); // maps and the scene tree
         stage("lights and tables");
         const NSUInteger lcLen = ((NSUInteger)1 << 20) * 5 * 4;
         if (!mLcBuf) mLcBuf = [mDev newBufferWithLength:lcLen options:MTLResourceStorageModePrivate | MTLResourceHazardTrackingModeUntracked];
         if (mPtN == 0)
         {
            cb = [mQueue commandBuffer];
            id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
            [bl fillBuffer:mLcBuf range:NSMakeRange(0, lcLen) value:0];
            [bl endEncoding];
            run(cb);
         }
         const int W = img.Width(), H = img.Height(), kTile = 32;
         for (int s = 0; s < std::max(1, spp) && ok; s++)
         {
            const int cur = 1 - mPtCur;
            struct { float invVP[16]; float info[4]; float em[4]; float lens[4], lr[4], lu[4], lf[4], fog[4], fogC[4], fogLo[4], fogHi[4], fogN[4], rest[4], tile[4]; } pu;
            constexpr float kRest = 0.5f;
            pu.rest[0] = mPtN >= 16 && mPtNoise > 0.0f ? kRest * mPtNoise : 0.0f; pu.rest[1] = pu.rest[2] = pu.rest[3] = 0.0f;
            pu.tile[0] = (float)fr.tileX; pu.tile[1] = (float)fr.tileY; pu.tile[2] = (float)fr.fullW; pu.tile[3] = (float)fr.fullH;
            if (const char* te = std::getenv("INFINITE_ENGINE_TILE"))
            {
               int tx = 0, ty = 0, tw = 0, th = 0;
               if (std::sscanf(te, "%d,%d,%d,%d", &tx, &ty, &tw, &th) == 4 && tw > 0 && th > 0)
               {
                  pu.tile[0] = (float)tx; pu.tile[1] = (float)ty; pu.tile[2] = (float)tw; pu.tile[3] = (float)th;
               }
            }
            pu.fog[0] = fr.fogDensity; pu.fog[1] = fr.fogAnisotropy; pu.fog[2] = fr.fogFalloff;
            for (int k = 0; k < 3; k++) { pu.fogC[k] = fr.fogColor[k]; pu.fogLo[k] = fr.fogMin[k]; pu.fogHi[k] = fr.fogMax[k]; }
            pu.fogN[0] = fr.fogPatch; pu.fogN[1] = 1.0f / std::max(fr.fogPatchSize, 1e-3f);
            static const bool sCache = !R3dAbOn("NOCACHE"); // off: every path runs its full length, for a reference
            pu.fogN[2] = sCache ? 1.0f : 0.0f; // the light cache
            // In haze and off shiny surfaces its cells are a little off, and more samples do not average that away. There its
            // share falls as 1/n once the picture is past a quick one: a quick render keeps the speed, a long one settles on the true light.
            pu.fogN[3] = mPtN < kLcFull ? 1.0f : (float)kLcFull / (float)(mPtN + 1);
            pu.fog[3] = fr.fogAbsorb[0]; pu.fogLo[3] = fr.fogAbsorb[1]; pu.fogHi[3] = fr.fogAbsorb[2];
            pu.lens[0] = fr.lensRadius; pu.lens[1] = fr.focusDist; pu.lens[2] = fr.bokeh[0]; pu.lens[3] = fr.bokeh[1];
            for (int k = 0; k < 3; k++) { pu.lr[k] = fr.camRight[k]; pu.lu[k] = fr.camUp[k]; pu.lf[k] = fr.camFwd[k]; }
            pu.lr[3] = fr.bokeh[2]; pu.lu[3] = fr.lensCatEye; pu.lf[3] = fr.lensDistortion; pu.fogC[3] = fr.lensCA;
            std::memcpy(pu.invVP, inv, 64);
            pu.info[0] = (float)mPtN; pu.info[1] = (float)std::max(1, bounces); pu.info[2] = (float)(mPtFrame++); pu.info[3] = (float)img.Width();
            const bool envLight = mEnvCdf && mEnvBound == mEnvTex; // the HDRI can be sampled as a light
            pu.em[0] = (float)ems.size(); pu.em[1] = pEm; pu.em[2] = envLight ? 1.0f : 0.0f; pu.em[3] = caus ? cU[4] : 0.0f;
            if (caus)
            {
               cb = [mQueue commandBuffer];
               id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
               [bl fillBuffer:mCausBuf range:NSMakeRange(0, mCausBuf.length) value:0];
               [bl endEncoding];
               MTLRenderPassDescriptor* cp = [MTLRenderPassDescriptor renderPassDescriptor];
               cp.colorAttachments[0].texture = mCausTgt;
               cp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
               cp.colorAttachments[0].storeAction = MTLStoreActionDontCare;
               id<MTLRenderCommandEncoder> ce = [cb renderCommandEncoderWithDescriptor:cp];
               [ce setRenderPipelineState:mCausPso];
               cU[6] = (float)mPtN;
               [ce setFragmentBytes:cU length:sizeof(cU) atIndex:0];
               [ce setFragmentBytes:&f length:sizeof(f) atIndex:1];
               [ce setFragmentBytes:&pu length:sizeof(pu) atIndex:2];
               [ce setFragmentBuffer:mArgBuf offset:0 atIndex:3];
               [ce setFragmentBuffer:infoBuf offset:0 atIndex:4];
               [ce setFragmentBuffer:mLightBuf offset:0 atIndex:6];
               [ce setFragmentBuffer:mCausBuf offset:0 atIndex:7];
               [ce useResource:mCausBuf usage:MTLResourceUsageRead | MTLResourceUsageWrite stages:MTLRenderStageFragment];
               [ce useResource:mTlas usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               for (const Gpu& g : mMeshes) { [ce useResource:g.RV() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; [ce useResource:g.RI() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RU()) [ce useResource:g.RU() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RW()) [ce useResource:g.RW() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RT()) [ce useResource:g.RT() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; }
               for (id<MTLAccelerationStructure> b in mBlas) [ce useResource:b usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               UseMerged(ce);
               [ce drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
               [ce endEncoding];
               run(cb);
            }
            id<MTLTexture> outs[3] = { mPtAcc[cur], mPtAux[cur], mPtGd[cur] };
            for (int y = 0, x = 0; y < H && ok;)
            {
               // Whole-width bands once a job holds a row of tiles, else part of one row.
               const int band = kJobMs > 0.0 ? (int)(mPtJobPx / (double)(W * kTile)) : H / kTile + 1;
               const int tw = x == 0 && band >= 1 ? W : std::min(W - x, std::max(1, (int)(mPtJobPx / (kTile * kTile))) * kTile);
               const int th = std::min(H - y, x == 0 && band >= 1 ? band * kTile : kTile);
               MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
               rp.renderTargetWidth = W; rp.renderTargetHeight = H; rp.defaultRasterSampleCount = 1;
               rp.tileWidth = rp.tileHeight = 16; // one core traces one tile: at 32 the last ones take 14 ms with the rest idle
               cb = [((mPtFlip++ & 1) ? mPtQueue : mQueue) commandBuffer];
               id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
               [e setRenderPipelineState:mPtPso];
               [e setFragmentBytes:&pu length:sizeof(pu) atIndex:0];
               [e setFragmentBytes:&f length:sizeof(f) atIndex:1];
               [e setFragmentBuffer:mArgBuf offset:0 atIndex:3];
               [e setFragmentBuffer:infoBuf offset:0 atIndex:4];
               [e setFragmentBuffer:mEmBuf offset:0 atIndex:5];
               [e setFragmentBuffer:mLightBuf offset:0 atIndex:6];
               [e setFragmentBuffer:caus ? mCausBuf : mEmBuf offset:0 atIndex:7];
               [e setFragmentBuffer:mLcBuf offset:0 atIndex:12];
               [e setFragmentTexture:ELut() atIndex:8];
               [e setFragmentTexture:mEnvBound atIndex:9];
               [e setFragmentTexture:mPtAcc[mPtCur] atIndex:0];
               [e setFragmentTexture:mPtAux[mPtCur] atIndex:1];
               [e setFragmentTexture:mPtGd[mPtCur] atIndex:2];
               for (int k = 0; k < 3; k++) [e setFragmentTexture:outs[k] atIndex:4 + k];
               [e setFragmentTexture:envLight ? mEnvCdf : mEnvBound atIndex:3];
               BindMaps(e);
               [e useResource:mTlas usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               for (const Gpu& g : mMeshes) { [e useResource:g.RV() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; [e useResource:g.RI() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RU()) [e useResource:g.RU() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RW()) [e useResource:g.RW() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; if (g.RT()) [e useResource:g.RT() usage:MTLResourceUsageRead stages:MTLRenderStageFragment]; }
               for (id<MTLAccelerationStructure> b in mBlas) [e useResource:b usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
               UseMerged(e);
               [e setScissorRect:MTLScissorRect{ (NSUInteger)x, (NSUInteger)y, (NSUInteger)tw, (NSUInteger)th }];
               [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
               [e endEncoding];
               send(cb, (double)tw * th);
               x += tw;
               if (x >= W) { x = 0; y += th; }
            }
            finish(0); // the next pass reads this one
            mPtCur = cur; mPtN++;
         }
         if (fr.settleMid)
         {
            if (gpuMs) *gpuMs = gpuSum;
            if (sProf) std::fprintf(stderr, "ENGINE_PROF jobs=%d longest_ms=%.1f\n", jobs, longest);
            return ok; // the last measured noise stands for the samples between
         }
         cb = [mQueue commandBuffer];
         id<MTLTexture> dn = mDenoise ? Denoise(cb, img.Width(), img.Height()) : nil;
         PtResolve(cb, img, fr, dn, dn ? 1.0f : 0.0f);
         run(cb);
         // Optional native AOV export (beauty, albedo, normal, depth, variance) when INFINITE_ENGINE_AOV_DIR is set.
         if (const char* aovDir = std::getenv("INFINITE_ENGINE_AOV_DIR"); aovDir && aovDir[0] && cb.status == MTLCommandBufferStatusCompleted && mPtN > 0)
         {
            const NSUInteger aw = (NSUInteger)img.Width(), ah = (NSUInteger)img.Height();
            id<MTLTexture> srcs[3] = { mPtAcc[mPtCur], mPtAux[mPtCur], mPtGd[mPtCur] };
            id<MTLBuffer> stg[3] = {};
            const NSUInteger bpr = aw * 16;
            id<MTLCommandBuffer> acb = [mQueue commandBuffer];
            id<MTLBlitCommandEncoder> abe = [acb blitCommandEncoder];
            for (int k = 0; k < 3; k++)
            {
               stg[k] = [mDev newBufferWithLength:bpr * ah options:MTLResourceStorageModeShared];
               [abe copyFromTexture:srcs[k] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                         sourceSize:MTLSizeMake(aw, ah, 1) toBuffer:stg[k] destinationOffset:0 destinationBytesPerRow:bpr destinationBytesPerImage:bpr * ah];
            }
            [abe endEncoding];
            [acb commit];
            [acb waitUntilCompleted];
            const float* accP = (const float*)stg[0].contents;
            const float* auxP = (const float*)stg[1].contents;
            const float* gdP  = (const float*)stg[2].contents;
            const size_t np = (size_t)aw * ah;
            std::vector<float> beauty(np * 3), albedo(np * 3), normal(np * 3), depth(np), var(np);
            for (size_t i = 0; i < np; i++)
            {
               const float hits = std::max(accP[i * 4 + 3], 1e-4f);
               const float br = accP[i * 4 + 0] / hits, bg = accP[i * 4 + 1] / hits, bb = accP[i * 4 + 2] / hits;
               beauty[i * 3 + 0] = br; beauty[i * 3 + 1] = bg; beauty[i * 3 + 2] = bb;
               albedo[i * 3 + 0] = auxP[i * 4 + 0] / hits; albedo[i * 3 + 1] = auxP[i * 4 + 1] / hits; albedo[i * 3 + 2] = auxP[i * 4 + 2] / hits;
               const float nx = gdP[i * 4 + 0], ny = gdP[i * 4 + 1], nz = gdP[i * 4 + 2];
               const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
               if (nl > 1e-5f) { normal[i * 3 + 0] = nx / nl; normal[i * 3 + 1] = ny / nl; normal[i * 3 + 2] = nz / nl; }
               depth[i] = gdP[i * 4 + 3] / hits;
               const float lum = 0.2126f * br + 0.7152f * bg + 0.0722f * bb;
               var[i] = std::max(auxP[i * 4 + 3] / hits - lum * lum, 0.0f) / hits;
            }
            auto dumpF = [&](const char* name, const float* data, size_t cnt) {
               std::string p = std::string(aovDir) + "/" + name;
               if (FILE* fp = std::fopen(p.c_str(), "wb")) { std::fwrite(data, sizeof(float), cnt, fp); std::fclose(fp); }
            };
            dumpF("beauty.f32", beauty.data(), beauty.size());
            dumpF("albedo.f32", albedo.data(), albedo.size());
            dumpF("normal.f32", normal.data(), normal.size());
            dumpF("depth.f32", depth.data(), depth.size());
            dumpF("variance.f32", var.data(), var.size());
            std::string mp = std::string(aovDir) + "/aovs.json";
            if (FILE* fp = std::fopen(mp.c_str(), "w"))
            {
               std::fprintf(fp, "{\"width\":%lu,\"height\":%lu,\"samples\":%d,\"passes\":[\"beauty.f32\",\"albedo.f32\",\"normal.f32\",\"depth.f32\",\"variance.f32\"]}\n", (unsigned long)aw, (unsigned long)ah, mPtN);
               std::fclose(fp);
            }
         }
         if (gpuMs) *gpuMs = gpuSum;
         if (sProf) std::fprintf(stderr, "ENGINE_PROF jobs=%d longest_ms=%.1f\n", jobs, longest);
         mPtNoise = -1.0f;
         if (dn && mDnHist && cb.status == MTLCommandBufferStatusCompleted)
         {
            const uint32_t* h = (const uint32_t*)mDnHist.contents;
            uint64_t total = 0, run = 0;
            for (int i = 0; i < 64; i++) total += h[i];
            for (int i = 0; i < 64 && total > 0; i++)
            {
               run += h[i];
               if (run * 100 >= total * 95) { mPtNoise = (float)(i + 1) / 400.0f; break; }
            }
         }
         return ok;
      }
      float PathTraceNoise() const override { return mPtNoise; }
      static constexpr int kLcFull = 16; // samples that lean on the light cache fully
      static const Oidn* CleanLib()
      {
         NSString* dir = [[NSBundle mainBundle] privateFrameworksPath];
         return Oidn::Get(dir ? std::string(dir.UTF8String) + "/libOpenImageDenoise.dylib" : std::string());
      }
      // The cleaner over mCleanBuf (colour, albedo, normal: float RGBA rows), colour cleaned in place. The session and
      // the buffers stay from frame to frame, so a movie sets the cleaner up once (CleanRest is the way back).
      bool CleanBuffers(NSUInteger w, NSUInteger h)
      {
         const NSUInteger len = w * h * 16;
         if (mCleanBuf[0] && mCleanBuf[0].length == len && mClean.Bound(w, h))
            return true;
         mClean.Rest();
         for (id<MTLBuffer> __strong& b : mCleanBuf) b = nil;
         for (id<MTLBuffer> __strong& b : mCleanBuf)
            if (!(b = [mDev newBufferWithLength:len options:MTLResourceStorageModeShared])) return false;
         return true;
      }
      bool CleanRun(const Oidn* o, NSUInteger w, NSUInteger h, std::string& why)
      {
         @autoreleasepool
         {
            if (!mClean.Open(o, 5 /* Metal */, why)) return false;
            if (!mClean.Bound(w, h) &&
                !mClean.Bind(w, h, [&](Oidn::H d, int k) { return o->NewSharedMetalBuffer(d, (__bridge void*)mCleanBuf[k]); }, why))
               return false;
            return mClean.Run(why);
         }
      }
      // Between frames the kept filters and pictures are about 350 MB at full HD. Where the scene leaves too little room
      // for them beside the tracing they go back, as they always did, and only the compiled cleaner stays.
      // INFINITE_ENGINE_CLEAN_KEEP=0 / 1 decides it by hand.
      void CleanRest()
      {
         static const int sKeep = [] { const char* e = std::getenv("INFINITE_ENGINE_CLEAN_KEEP"); return e ? std::atoi(e) : -1; }();
         const bool roomy = mDev.currentAllocatedSize < mDev.recommendedMaxWorkingSetSize / 2;
         if (sKeep >= 0 ? sKeep > 0 : roomy)
            return;
         mClean.Rest();
         for (id<MTLBuffer> __strong& b : mCleanBuf) b = nil;
         mCleanRaw = {}; mCleanVar = {}; mCleanDist = {};
      }
      // Its first run compiles its Metal programs (about a second): a 64-pixel picture does that while the real one traces.
      void PathTraceCleanWarm() override
      {
         if (std::exchange(mCleanWarmed, true)) return;
         mCleanWarm = std::thread([this] { // joined before anything else touches the cleaner
            @autoreleasepool
            {
               const Oidn* o = CleanLib();
               std::string why;
               if (o && CleanBuffers(64, 64)) CleanRun(o, 64, 64, why);
            }
         });
      }
      bool PathTraceClean(SharedImage& target, const engine::Frame& fr, std::string& why) override
      {
         @autoreleasepool
         {
            const Oidn* o = CleanLib();
            if (!o) { why = "Open Image Denoise is not installed (or older than 2.0)"; return false; }
            MetalImage& img = static_cast<MetalImage&>(target);
            const NSUInteger w = (NSUInteger)img.Width(), h = (NSUInteger)img.Height(), row = w * 16;
            if (!mPtAcc[mPtCur] || mPtN < 1 || mPtAcc[mPtCur].width != w || mPtAcc[mPtCur].height != h) { why = "no traced picture"; return false; }
            id<MTLTexture> src[3] = { mPtAcc[mPtCur], mPtAux[mPtCur], mPtGd[mPtCur] };
            // The spare half of the sample targets and the simple cleaner's textures are not read again: their room
            // (about 170 MB at full HD) goes to the cleaner. The next pass makes them anew.
            mPtAcc[1 - mPtCur] = mPtAux[1 - mPtCur] = mPtGd[1 - mPtCur] = nil;
            mDnC[0] = mDnC[1] = mDnG = mDnA = nil;
            const auto t0 = std::chrono::steady_clock::now();
            if (mCleanWarm.joinable()) mCleanWarm.join();
            if (!CleanBuffers(w, h)) { why = "out of memory"; return false; }
            id<MTLBuffer> __strong* buf = mCleanBuf;
            id<MTLCommandBuffer> cb = [mQueue commandBuffer];
            id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
            for (int k = 0; k < 3; k++)
            {
               [bl copyFromTexture:src[k] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                          toBuffer:buf[k] destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row * h];
            }
            [bl endEncoding];
            [cb commit];
            WaitChecked(cb, "PathTraceClean");
            float* c = (float*)buf[0].contents; float* a = (float*)buf[1].contents; float* n = (float*)buf[2].contents;
            const bool mix = mPtN >= 8; // fewer samples do not know their own noise
            mCleanRaw.resize(mix ? w * h * 3 : 0); mCleanVar.resize(mix ? w * h : 0);
            clean::Means(c, a, n, mix ? mCleanRaw.data() : nullptr, mCleanVar.data(), (int)w, (int)h);
            const auto t1 = std::chrono::steady_clock::now();
            if (!CleanRun(o, w, h, why)) { mClean.Rest(); return false; }
            const auto t2 = std::chrono::steady_clock::now();
            if (mix)
            {
               clean::DropSpecks(mCleanRaw.data(), mCleanVar.data(), (int)w, (int)h);
               clean::Mix(c, mCleanRaw.data(), mCleanVar.data(), mCleanDist, (int)w, (int)h);
            }
            if (std::getenv("INFINITE_ENGINE_PROF"))
            {
               const auto t3 = std::chrono::steady_clock::now();
               auto ms = [](auto x, auto y) { return std::chrono::duration<double, std::milli>(y - x).count(); };
               std::fprintf(stderr, "ENGINE_PROF clean gpu_mb=%.0f prepare=%.0fms denoise=%.0fms mix=%.0fms\n",
                            mDev.currentAllocatedSize / 1048576.0, ms(t0, t1), ms(t1, t2), ms(t2, t3));
            }
            // INFINITE_ENGINE_LIGHT=file: the cleaned light as float RGBA, so exposure, contrast and sun glare can be set later without a render.
            // A '#' in the name becomes the running number of the cleaned picture, so a movie keeps every frame's light.
            if (const char* lp = std::getenv("INFINITE_ENGINE_LIGHT"); lp && *lp)
            {
               std::string name = lp;
               if (const size_t at = name.find('#'); at != std::string::npos)
               {
                  char num[16]; std::snprintf(num, sizeof num, "%06d", mLightCount++);
                  name.replace(at, 1, num);
               }
               const std::string part = name + ".part"; // renamed when whole: a reader never sees half a picture
               bool all = false;
               if (FILE* lf = fopen(part.c_str(), "wb"))
               {
                  all = fwrite(c, row, h, lf) == h;
                  all = fclose(lf) == 0 && all && std::rename(part.c_str(), name.c_str()) == 0;
               }
               if (!all) fprintf(stderr, "Infinite: could not write %s\n", name.c_str());
            }
            MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:w height:h mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
            id<MTLTexture> out = [mDev newTextureWithDescriptor:td];
            if (!out) { why = "out of memory"; return false; }
            cb = [mQueue commandBuffer];
            bl = [cb blitCommandEncoder];
            [bl copyFromBuffer:buf[0] sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:row * h sourceSize:MTLSizeMake(w, h, 1)
                     toTexture:out destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
            [bl endEncoding];
            PtResolve(cb, img, fr, out, 2.0f);
            [cb commit];
            WaitChecked(cb, "PathTraceClean");
            CleanRest();
            return cb.status == MTLCommandBufferStatusCompleted;
         }
      }

   private:
      // INFINITE_HOLD_RESIDENT=1 (a movie on a small Mac): the scene stays in memory between frames. Without it the system lets
      // go of about 700 MB in the seconds a frame spends on the CPU and takes it back in one go, a jolt that starves the Mac.
      void HoldResident()
      {
         static const bool sOn = std::getenv("INFINITE_HOLD_RESIDENT") != nullptr;
         if (!sOn) return;
         if (@available(macOS 15.0, *))
         {
            id<MTLResidencySet> set = (id<MTLResidencySet>)mHeld;
            if (!set)
            {
               NSError* err = nil;
               set = [mDev newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:&err];
               if (!set) return;
               mHeld = set;
               [mQueue addResidencySet:set];
            }
            auto add = [&](id a) { if (a) [set addAllocation:(id<MTLAllocation>)a]; };
            [set removeAllAllocations];
            for (const Gpu& g : mMeshes) { add(g.vb); add(g.ib); add(g.RV()); add(g.RI()); add(g.RU()); }
            for (id<MTLAccelerationStructure> b in mBlas) add(b);
            for (id<MTLAccelerationStructure> b in mMgBlas) add(b);
            add(mTlas); add(mEnvTex); add(mEnvCdf); add(mPtAcc[mPtCur]); add(mPtAux[mPtCur]); add(mPtGd[mPtCur]);
            [set commit];
            [set requestResidency];
         }
      }
      id mHeld = nil;
      // Accumulated samples to the picture. dnMode 0: as traced; 1: dn is the a-trous light (times albedo); 2: dn is the colour.
      void PtResolve(id<MTLCommandBuffer> cb, MetalImage& img, const engine::Frame& fr, id<MTLTexture> dn, float dnMode)
      {
         MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
         rp.colorAttachments[0].texture = img.Tex();
         rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
         rp.colorAttachments[0].storeAction = MTLStoreActionStore;
         id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
         float ru[8] = { (float)mPtN, (float)fr.tonemap, fr.exposure, dnMode, fr.clearSrgb[0], fr.clearSrgb[1], fr.clearSrgb[2], 0 };
         [e setRenderPipelineState:mPtResPso];
         [e setFragmentBytes:ru length:sizeof(ru) atIndex:0];
         [e setFragmentTexture:mPtAcc[mPtCur] atIndex:0];
         [e setFragmentTexture:mPtAux[mPtCur] atIndex:1];
         [e setFragmentTexture:dn ? dn : mPtAcc[mPtCur] atIndex:2];
         [e setFragmentTexture:dnMode == 1.0f ? mDnG : mPtGd[mPtCur] atIndex:3];
         [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
         [e endEncoding];
         Bloom(cb, img, fr, img.Tex().pixelFormat);
      }
      void CullBatches(id<MTLCommandBuffer> cb, const engine::Frame& fr, int widthPx)
      {
         if (fr.batches.empty() || !mCullPso)
            return;
         mBatchGpu.resize(fr.batches.size());
         id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
         for (size_t bi = 0; bi < fr.batches.size(); bi++)
         {
            const engine::InstanceBatch& b = fr.batches[bi];
            BatchGpu& bg = mBatchGpu[bi];
            if (b.mesh < 0 || b.mesh >= (int)mMeshes.size() || b.Count() == 0)
               continue;
            const NSUInteger n = b.Count();
            if (!bg.models || bg.cap < n)
            {
               bg.models = [mDev newBufferWithLength:n * 64 options:MTLResourceStorageModeShared];
               bg.visMesh = [mDev newBufferWithLength:n * 4 options:MTLResourceStorageModePrivate];
               bg.visPt = [mDev newBufferWithLength:n * 4 options:MTLResourceStorageModePrivate];
               bg.cnt = [mDev newBufferWithLength:8 options:MTLResourceStorageModeShared];
               std::memset(bg.cnt.contents, 0, 8);
               bg.argsMesh = [mDev newBufferWithLength:20 options:MTLResourceStorageModePrivate];
               bg.argsPt = [mDev newBufferWithLength:16 options:MTLResourceStorageModePrivate];
               bg.cap = n;
            }
            std::memcpy(bg.models.contents, b.models.data(), n * 64);
            const Gpu& g = mMeshes[b.mesh];
            const float rad = std::sqrt(std::max({ g.lo[0]*g.lo[0], g.hi[0]*g.hi[0] }) + std::max({ g.lo[1]*g.lo[1], g.hi[1]*g.hi[1] }) + std::max({ g.lo[2]*g.lo[2], g.hi[2]*g.hi[2] }));
            struct { float vp[16]; float info[4]; } cu;
            std::memcpy(cu.vp, fr.viewProj, 64);
            cu.info[0] = (float)n; cu.info[1] = rad; cu.info[2] = (float)widthPx; cu.info[3] = 10.0f;
            [ce setComputePipelineState:mCullPso];
            [ce setBytes:&cu length:sizeof(cu) atIndex:0];
            [ce setBuffer:bg.models offset:0 atIndex:1];
            [ce setBuffer:bg.visMesh offset:0 atIndex:2];
            [ce setBuffer:bg.visPt offset:0 atIndex:3];
            [ce setBuffer:bg.cnt offset:0 atIndex:4];
            [ce dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            [ce memoryBarrierWithScope:MTLBarrierScopeBuffers];
            [ce setComputePipelineState:mArgsPso];
            [ce setBuffer:bg.cnt offset:0 atIndex:0];
            [ce setBuffer:bg.argsMesh offset:0 atIndex:1];
            [ce setBuffer:bg.argsPt offset:0 atIndex:2];
            const uint32_t ic = (uint32_t)g.count;
            [ce setBytes:&ic length:4 atIndex:3];
            [ce dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
            [ce memoryBarrierWithScope:MTLBarrierScopeBuffers];
         }
         [ce endEncoding];
      }
      static constexpr int kCausSide = 256; // photons per settle pass: kCausSide^2
      bool CausPipeline()
      {
         if (mCausPso && mCausBuf && mCausTgt)
            return true;
         NSError* err = nil;
         MTLRenderPipelineDescriptor* a = [MTLRenderPipelineDescriptor new];
         a.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
         a.fragmentFunction = [mLib newFunctionWithName:@"caus_fs"];
         a.colorAttachments[0].pixelFormat = MTLPixelFormatR8Unorm;
         a.colorAttachments[0].writeMask = MTLColorWriteMaskNone;
         mCausPso = [mDev newRenderPipelineStateWithDescriptor:a error:&err];
         if (!mCausPso) { EngineFail(@"caustics pipeline", err); return false; }
         mCausBuf = [mDev newBufferWithLength:(NSUInteger)(1u << 19) * 16 options:MTLResourceStorageModePrivate];
         MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:kCausSide height:kCausSide mipmapped:NO];
         td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModePrivate;
         mCausTgt = [mDev newTextureWithDescriptor:td];
         return mCausBuf && mCausTgt;
      }
      int mPtKind = 0;
      bool PtPipeline(MTLPixelFormat fmt, const engine::Frame& fr)
      {
         bool cut = false, plain = true; // the shader's kCut and kPlain
         for (const engine::Instance& in : fr.instances)
         {
            const bool c = CutOut(in);
            cut |= c;
            if (in.castShadow && ((!c && (in.opacity < 1.0f || in.mapOpacity >= 0)) || in.noShadowMask != 0)) plain = false;
         }
         if (@available(macOS 12.0, *)) {} else { plain = plain && !cut; cut = false; }
         const int kind = (cut ? 1 : 0) | (plain ? 2 : 0);
         if (mPtPso && mPtResPso && mPtFmt == fmt && mPtKind == kind)
            return true;
         mPtKind = kind;
         NSError* err = nil;
         MTLRenderPipelineDescriptor* a = [MTLRenderPipelineDescriptor new];
         a.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
         MTLFunctionConstantValues* cv = [MTLFunctionConstantValues new];
         [cv setConstantValue:&cut type:MTLDataTypeBool atIndex:6];
         [cv setConstantValue:&plain type:MTLDataTypeBool atIndex:7];
         a.fragmentFunction = [mLib newFunctionWithName:@"pt_fs" constantValues:cv error:&err];
         if (!a.fragmentFunction) { EngineFail(@"pt shader", err); return false; }
         a.rasterSampleCount = 1; // no attachments: pt_fs writes textures
         mPtPso = [mDev newRenderPipelineStateWithDescriptor:a error:&err];
         if (!mPtPso) EngineFail(@"pt pipeline", err);
         MTLRenderPipelineDescriptor* b = [MTLRenderPipelineDescriptor new];
         b.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
         b.fragmentFunction = [mLib newFunctionWithName:@"ptres_fs"];
         b.colorAttachments[0].pixelFormat = fmt;
         mPtResPso = [mDev newRenderPipelineStateWithDescriptor:b error:&err];
         if (!mPtResPso) EngineFail(@"pt resolve pipeline", err);
         mDnPrepPso = [mDev newComputePipelineStateWithFunction:[mLib newFunctionWithName:@"dn_prep_k"] error:&err];
         mDnAtrousPso = [mDev newComputePipelineStateWithFunction:[mLib newFunctionWithName:@"dn_atrous_k"] error:&err];
         if (!mDnPrepPso || !mDnAtrousPso) EngineFail(@"settle denoiser pipeline", err);
         mPtFmt = fmt;
         return mPtPso && mPtResPso && mDnPrepPso && mDnAtrousPso;
      }
      bool PtTargets(int w, int h)
      {
         const bool keep = mPtAcc[mPtCur] && (int)mPtAcc[mPtCur].width == w && (int)mPtAcc[mPtCur].height == h;
         if (keep && mPtAcc[1 - mPtCur])
            return true;
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:w height:h mipmapped:NO];
         d.usage = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead;
         d.storageMode = MTLStorageModePrivate;
         d.hazardTrackingMode = MTLHazardTrackingModeUntracked; // tiles never overlap, so jobs may; PathTrace waits per pass
         for (int k = 0; k < 2; k++)
         {
            if (keep && k == mPtCur) continue; // the cleaner gave back only the other half: the samples so far stay
            mPtAcc[k] = [mDev newTextureWithDescriptor:d]; mPtAux[k] = [mDev newTextureWithDescriptor:d]; mPtGd[k] = [mDev newTextureWithDescriptor:d];
         }
         mDnC[0] = mDnC[1] = mDnG = mDnA = nil; // made on the first denoised resolve at this size
         if (!keep) mPtN = 0;
         return mPtAcc[0] && mPtAcc[1] && mPtAux[0] && mPtAux[1] && mPtGd[0] && mPtGd[1];
      }
      bool DnTargets(int w, int h)
      {
         if (mDnG) return true;
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
         d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
         d.storageMode = MTLStorageModePrivate;
         mDnC[0] = [mDev newTextureWithDescriptor:d]; mDnC[1] = [mDev newTextureWithDescriptor:d]; mDnA = [mDev newTextureWithDescriptor:d];
         mDnG = [mDev newTextureWithDescriptor:d];
         return mDnC[0] && mDnC[1] && mDnA && mDnG;
      }
      // Settle denoiser (PLAN 1.5): demodulate, five a-trous steps over the lighting; returns the filtered texture.
      id<MTLTexture> Denoise(id<MTLCommandBuffer> cb, int w, int h)
      {
         if (!DnTargets(w, h)) return nil;
         if (!mDnHist) mDnHist = [mDev newBufferWithLength:64 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
         std::memset(mDnHist.contents, 0, 64 * sizeof(uint32_t)); // the caller waits for this command buffer before the next one
         id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
         const MTLSize tg = MTLSizeMake(16, 16, 1), grid = MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1);
         struct { int step; float n; float sigL; float pad; } du = { 1, 0.0f, mDnSigL, 0.0f };
         [ce setComputePipelineState:mDnPrepPso];
         [ce setTexture:mPtAcc[mPtCur] atIndex:0]; [ce setTexture:mPtAux[mPtCur] atIndex:1]; [ce setTexture:mPtGd[mPtCur] atIndex:2];
         [ce setTexture:mDnC[0] atIndex:3]; [ce setTexture:mDnG atIndex:4]; [ce setTexture:mDnA atIndex:5];
         [ce setBytes:&du length:sizeof(du) atIndex:0];
         [ce setBuffer:mDnHist offset:0 atIndex:1];
         [ce dispatchThreads:grid threadsPerThreadgroup:tg];
         [ce setComputePipelineState:mDnAtrousPso];
         int c = 0;
         for (int i = 0; i < mDnSteps; i++)
         {
            du.step = 1 << i;
            [ce setTexture:mDnC[c] atIndex:0]; [ce setTexture:mDnG atIndex:1]; [ce setTexture:mDnC[1 - c] atIndex:2]; [ce setTexture:mDnA atIndex:3];
            [ce setBytes:&du length:sizeof(du) atIndex:0];
            [ce dispatchThreads:grid threadsPerThreadgroup:tg];
            c = 1 - c;
         }
         [ce endEncoding];
         return mDnC[c];
      }
      id<MTLRenderPipelineState> mPtPso = nil, mPtResPso = nil;
      id<MTLComputePipelineState> mDnPrepPso = nil, mDnAtrousPso = nil;
      id<MTLBuffer> mDnHist = nil; // dn_prep_k's 64-bin relative-error histogram
      float mPtNoise = -1.0f;
      std::thread mCleanWarm; bool mCleanWarmed = false; // joined before the first clean and on the way out
      id<MTLBuffer> mCleanBuf[3] = { nil, nil, nil };    // colour, albedo, normal; freed after mClean, which wraps them
      CleanSession mClean;
      std::vector<float> mCleanRaw, mCleanVar, mCleanDist;
      id<MTLTexture> mPtAcc[2] = { nil, nil }, mPtAux[2] = { nil, nil }, mPtGd[2] = { nil, nil };
      id<MTLTexture> mDnC[2] = { nil, nil }, mDnG = nil, mDnA = nil;
      // On by default; INFINITE_ENGINE_DENOISE=0 turns it off, _DNSTEPS (5) and _DNSIGL (4) are A/B knobs.
      const bool mDenoise = [] { const char* e = getenv("INFINITE_ENGINE_DENOISE"); return !e || atoi(e) > 0; }();
      const int mDnSteps = [] { const char* e = getenv("INFINITE_ENGINE_DNSTEPS"); return e ? atoi(e) : 5; }();
      const float mDnSigL = [] { const char* e = getenv("INFINITE_ENGINE_DNSIGL"); return e ? (float)atof(e) : 4.0f; }();
      double mPtJobPx = 64 * 64; // pixels in the next settle job
      id<MTLCommandQueue> mPtQueue = nil; // the second queue for settle jobs
      unsigned mPtFlip = 0;
      int mPtCur = 0, mPtN = 0, mPtFrame = 0, mLightCount = 0; MTLPixelFormat mPtFmt = MTLPixelFormatInvalid;
   private:

      bool EnsureShadowTex(int size)
      {
         if (mShadowTex && (int)mShadowTex.width == size)
            return true;
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:size height:size mipmapped:NO];
         d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
         d.storageMode = MTLStorageModePrivate;
         mShadowTex = [mDev newTextureWithDescriptor:d];
         return mShadowTex != nil;
      }
      // Fits an orthographic depth map to the scene's bounding sphere, as Render 3D does, and draws it.
      bool ShadowPass(id<MTLCommandBuffer> cb, const engine::Frame& fr, FrameU& f)
      {
         const engine::Shadow& sh = fr.shadow;
         if (!sh.enabled || fr.lights.empty() || !fr.lights[0].castShadow || fr.lights[0].type == engine::LightType::Point || fr.lights[0].type == engine::LightType::Area ||
             fr.lights[0].type == engine::LightType::Ambient || !EnsureShadowTex(sh.size))
            return false;
         float VP[16];
         const auto bounds = [&](int mesh, float* lo, float* hi) {
            if (mesh < 0 || mesh >= (int)mMeshes.size())
               return false;
            std::memcpy(lo, mMeshes[mesh].lo, 12); std::memcpy(hi, mMeshes[mesh].hi, 12);
            return true;
         };
         if (!ShadowFit(fr, bounds, f, VP))
            return false;

         MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
         pass.depthAttachment.texture = mShadowTex;
         pass.depthAttachment.loadAction = MTLLoadActionClear;
         pass.depthAttachment.storeAction = MTLStoreActionStore;
         pass.depthAttachment.clearDepth = 1.0;
         id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
         [enc setRenderPipelineState:mShPso];
         [enc setDepthStencilState:mDs];
         [enc setCullMode:MTLCullModeNone];
         [enc setVertexBytes:VP length:64 atIndex:1];
         [enc setRenderPipelineState:mShPsoRun];
         [enc setVertexBuffer:mInstBuf offset:0 atIndex:10];
         [enc setVertexBuffer:mWhoBuf offset:0 atIndex:14];
         for (const auto& r : mRuns)
         {
            if (!fr.instances[r.first].castShadow || (fr.instances[r.first].noShadowMask & 1u))
               continue; // row 4.2: an object linked out of light 0's shadow
            const Gpu& g = mMeshes[fr.instances[r.first].mesh];
            [enc setVertexBuffer:g.vb offset:0 atIndex:0];
            [enc setVertexBytes:&r.at length:4 atIndex:11];
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:g.count indexType:MTLIndexTypeUInt32 indexBuffer:g.ib
                         indexBufferOffset:0 instanceCount:r.count];
         }
         [enc endEncoding];
         return true;
      }
      // C6: r_fs specialised (mrt, ray: -1 left to its default, the feature bits), cached per library.
      std::map<int, id<MTLFunction>> mFsCache;
      uint32_t mFeat = kFeatAll, mFeatWant = kFeatAll;
      int mFeatHold = 0;
      bool mFresh = false; // pipelines taken over from the shot before: the first frame picks its own features
      id<MTLFunction> FsFn(bool mrt, int ray, uint32_t feat, NSError** fe)
      {
         const int key = (int)feat | (mrt ? 16 : 0) | ((ray + 1) << 5);
         auto it = mFsCache.find(key);
         if (it != mFsCache.end()) return it->second;
         MTLFunctionConstantValues* cv = [MTLFunctionConstantValues new];
         bool b = mrt; [cv setConstantValue:&b type:MTLDataTypeBool atIndex:0];
         if (ray >= 0) { b = ray != 0; [cv setConstantValue:&b type:MTLDataTypeBool atIndex:1]; }
         for (int k = 0; k < 4; k++) { b = (feat >> k) & 1u; [cv setConstantValue:&b type:MTLDataTypeBool atIndex:(NSUInteger)(2 + k)]; }
         id<MTLFunction> fn = [mLib newFunctionWithName:@"r_fs" constantValues:cv error:fe];
         if (fn) mFsCache[key] = fn;
         return fn;
      }
      // The frame's feature set: a new feature switches at once; dropping one waits 120 frames, so a value that
      // flickers across zero never rebuilds the pipelines every frame.
      uint32_t PickFeatures(const engine::Frame& fr)
      {
         if (std::getenv("INFINITE_ENGINE_FSALL")) return kFeatAll; // A/B: the one big shader
         const uint32_t want = SurfaceFeatures(fr);
         if (!mPso || std::exchange(mFresh, false) || (want & ~mFeat) != 0u) { mFeatHold = 0; return want; }
         if (want == mFeat) { mFeatHold = 0; return mFeat; }
         if (want != mFeatWant) { mFeatWant = want; mFeatHold = 0; }
         return ++mFeatHold >= 120 ? want : mFeat;
      }
      bool Pipeline(MTLPixelFormat fmt) { return Pipeline(fmt, mFeat); }
      bool Pipeline(MTLPixelFormat fmt, uint32_t feat)
      {
         if (mPso && mFmt == fmt && mFeat == feat)
            return true;
         mFeat = feat; mFeatHold = 0;
         MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
         pd.vertexFunction = [mLib newFunctionWithName:@"r_vs"];
         NSError* fe = nil;
         mFsFn = FsFn(true, -1, feat, &fe);
         id<MTLFunction> fsDir = FsFn(false, -1, feat, &fe);
         if (!mFsFn || !fsDir) EngineFail(@"r_fs specialisation", fe);
         pd.fragmentFunction = mFsFn;
         pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
         pd.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
         pd.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
         pd.colorAttachments[3].pixelFormat = MTLPixelFormatRGBA32Float;
         pd.colorAttachments[4].pixelFormat = MTLPixelFormatR32Uint;
         pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
         NSError* err = nil;
         mPso = [mDev newRenderPipelineStateWithDescriptor:pd error:&err];
         MTLRenderPipelineDescriptor* rd = [MTLRenderPipelineDescriptor new];
         rd.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
         rd.fragmentFunction = [mLib newFunctionWithName:@"res_fs"];
         rd.colorAttachments[0].pixelFormat = fmt;
         rd.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
         rd.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
         mResPso = [mDev newRenderPipelineStateWithDescriptor:rd error:&err];
         {
            MTLRenderPipelineDescriptor* ad = [MTLRenderPipelineDescriptor new];
            ad.vertexFunction = rd.vertexFunction;
            ad.fragmentFunction = [mLib newFunctionWithName:@"at_fs"];
            ad.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
            mAtPso = [mDev newRenderPipelineStateWithDescriptor:ad error:&err];
            ad.fragmentFunction = [mLib newFunctionWithName:@"comp_fs"];
            ad.colorAttachments[0].pixelFormat = fmt;
            mCompPso = [mDev newRenderPipelineStateWithDescriptor:ad error:&err];
            if (!mAtPso || !mCompPso) EngineFail(@"denoise pipeline", err);
            ad.fragmentFunction = [mLib newFunctionWithName:@"tr_fs"];
            ad.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
            ad.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
            mTrPso = [mDev newRenderPipelineStateWithDescriptor:ad error:&err];
            if (!mTrPso) EngineFail(@"trace pipeline", err);
            mWlPso = [mDev newComputePipelineStateWithFunction:[mLib newFunctionWithName:@"wl_k"] error:&err];
            if (!mWlPso) EngineFail(@"light memory pipeline", err);
         }
         MTLRenderPipelineDescriptor* dd2 = [MTLRenderPipelineDescriptor new];
         dd2.vertexFunction = pd.vertexFunction;
         dd2.fragmentFunction = fsDir;
         dd2.colorAttachments[0].pixelFormat = fmt;
         dd2.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
         mPsoDir = [mDev newRenderPipelineStateWithDescriptor:dd2 error:&err];
         {
            id<MTLFunction> rr = [mLib newFunctionWithName:@"rr_vs"];
            dd2.vertexFunction = rr;
            mPsoRunDir = [mDev newRenderPipelineStateWithDescriptor:dd2 error:&err];
            dd2.vertexFunction = pd.vertexFunction;
            id<MTLFunction> keep = pd.vertexFunction;
            pd.vertexFunction = rr;
            mPsoRun = [mDev newRenderPipelineStateWithDescriptor:pd error:&err];
            // Depth prepass: the same vertex function, no fragment work, so the shaded pass (and its rays) runs once per pixel.
            {
               mFsDirFn = fsDir;
               MTLRenderPipelineDescriptor* vd = [MTLRenderPipelineDescriptor new];
               vd.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
               vd.fragmentFunction = [mLib newFunctionWithName:@"vis_fs"];
               vd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
               vd.colorAttachments[1].pixelFormat = MTLPixelFormatRG32Float;
               vd.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
               vd.colorAttachments[3].pixelFormat = MTLPixelFormatRGBA16Float; // row 5.6: fog fill
               mVisPso = [mDev newRenderPipelineStateWithDescriptor:vd error:&err];
               if (!mVisPso) EngineFail(@"shadow mask pipeline", err);
            }
            pd.vertexFunction = keep;
            if (!mPsoRun || !mPsoRunDir) EngineFail(@"run pipeline", err);
            {
               id<MTLFunction> fsLite = FsFn(false, 0, feat, &fe);
               dd2.vertexFunction = rr; dd2.fragmentFunction = fsLite;
               mPsoRunDirLite = fsLite ? [mDev newRenderPipelineStateWithDescriptor:dd2 error:&err] : nil;
               dd2.vertexFunction = pd.vertexFunction; dd2.fragmentFunction = fsDir;
            }
         }
         {
            MTLRenderPipelineDescriptor* bd = [MTLRenderPipelineDescriptor new];
            bd.vertexFunction = [mLib newFunctionWithName:@"ri_vs"];
            bd.fragmentFunction = fsDir;
            bd.colorAttachments[0].pixelFormat = fmt;
            bd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
            mPsoBatch = [mDev newRenderPipelineStateWithDescriptor:bd error:&err];
            {
               MTLRenderPipelineDescriptor* pp = [MTLRenderPipelineDescriptor new];
               pp.vertexFunction = [mLib newFunctionWithName:@"rp_vs"];
               pp.fragmentFunction = [mLib newFunctionWithName:@"rp_fs"];
               pp.colorAttachments[0].pixelFormat = fmt;
               pp.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
               mPsoPt = [mDev newRenderPipelineStateWithDescriptor:pp error:&err];
               pp.fragmentFunction = mFsFn;
               pp.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
               pp.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
               pp.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
               pp.colorAttachments[3].pixelFormat = MTLPixelFormatRGBA32Float;
               pp.colorAttachments[4].pixelFormat = MTLPixelFormatR32Uint;
               mPsoPtMrt = [mDev newRenderPipelineStateWithDescriptor:pp error:&err];
               mCullPso = [mDev newComputePipelineStateWithFunction:[mLib newFunctionWithName:@"cull_k"] error:&err];
               mArgsPso = [mDev newComputePipelineStateWithFunction:[mLib newFunctionWithName:@"args_k"] error:&err];
               if (!mPsoPt || !mPsoPtMrt || !mCullPso || !mArgsPso) EngineFail(@"point/cull pipeline", err);
            }
            bd.fragmentFunction = mFsFn;
            bd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
            bd.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
            bd.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
            bd.colorAttachments[3].pixelFormat = MTLPixelFormatRGBA32Float;
            bd.colorAttachments[4].pixelFormat = MTLPixelFormatR32Uint;
            mPsoBatchMrt = [mDev newRenderPipelineStateWithDescriptor:bd error:&err];
            if (!mPsoBatch || !mPsoBatchMrt) EngineFail(@"batch pipeline", err);
         }
         if (!mPsoDir) EngineFail(@"direct pipeline", err);
         if (!mResPso) EngineFail(@"resolve pipeline", err);
         MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
         dd.depthCompareFunction = MTLCompareFunctionLess;
         dd.depthWriteEnabled = YES;
         mDs = [mDev newDepthStencilStateWithDescriptor:dd];
         dd.depthCompareFunction = MTLCompareFunctionLessEqual;
         dd.depthWriteEnabled = NO;
         mDsEq = [mDev newDepthStencilStateWithDescriptor:dd];
         mFmt = fmt;
         mInvTried = false; mPrePso = nil; mPsoRunInv = nil; mPsoRunDirInv = nil; // rebuilt for the new format on first use
         {
            MTLRenderPipelineDescriptor* gd = [MTLRenderPipelineDescriptor new];
            gd.vertexFunction = [mLib newFunctionWithName:@"sky_vs"];
            gd.fragmentFunction = [mLib newFunctionWithName:@"bg_fs"];
            gd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
            gd.colorAttachments[0].pixelFormat = fmt;
            mBgPsoDir = [mDev newRenderPipelineStateWithDescriptor:gd error:&err];
            gd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
            gd.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
            gd.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
            gd.colorAttachments[3].pixelFormat = MTLPixelFormatRGBA32Float;
            gd.colorAttachments[4].pixelFormat = MTLPixelFormatR32Uint;
            for (int k = 1; k < 5; k++) gd.colorAttachments[k].writeMask = MTLColorWriteMaskNone;
            mBgPsoMrt = [mDev newRenderPipelineStateWithDescriptor:gd error:&err];
            if (!mBgPsoDir || !mBgPsoMrt) EngineFail(@"background pipeline", err);
            MTLDepthStencilDescriptor* bd = [MTLDepthStencilDescriptor new];
            bd.depthCompareFunction = MTLCompareFunctionAlways;
            bd.depthWriteEnabled = NO;
            mDsBg = [mDev newDepthStencilStateWithDescriptor:bd];
         }
         MTLRenderPipelineDescriptor* sd = [MTLRenderPipelineDescriptor new];
         sd.vertexFunction = [mLib newFunctionWithName:@"sh_vs"];
         sd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
         mShPso = [mDev newRenderPipelineStateWithDescriptor:sd error:&err];
         sd.vertexFunction = [mLib newFunctionWithName:@"shr_vs"];
         mShPsoRun = [mDev newRenderPipelineStateWithDescriptor:sd error:&err];
         return mPso != nil && mPsoDir != nil && mDs != nil && mShPso != nil && mResPso != nil && mPsoRun != nil && mPsoRunDir != nil && mShPsoRun != nil;
      }
      bool Depth(int w, int h)
      {
         if (mDepth && (int)mDepth.width == w && (int)mDepth.height == h)
            return true;
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:w height:h mipmapped:NO];
         d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; // the shadow mask pass reads the prepass depth
         d.storageMode = MTLStorageModePrivate;
         mDepth = [mDev newTextureWithDescriptor:d];
         return mDepth != nil;
      }
      id<MTLDevice> mDev;
      id<MTLCommandQueue> mQueue;
      id<MTLLibrary> mLib = nil;
      id<MTLRenderPipelineState> mPso = nil;
      id<MTLDepthStencilState> mDs = nil, mDsEq = nil;
      id<MTLRenderPipelineState> mPrePso = nil, mVisPso = nil, mPsoRunInv = nil, mPsoRunDirInv = nil;
      id<MTLFunction> mFsDirFn = nil;
      id<MTLLibrary> mInvLib = nil;
      bool mInvTried = false;
      // The invariant prepass + run pipelines, built the first time RT shadows are on (a second compile of the shader).
      bool EnsureInv()
      {
         if (mInvTried) return mPrePso && mPsoRunInv && mPsoRunDirInv;
         mInvTried = true;
         NSError* err = nil;
         if (!mInvLib) // kept across feature switches (C6): only its rr_vs is used, and the source compile is slow
         {
            MTLCompileOptions* co = [MTLCompileOptions new];
            co.languageVersion = MslVersion();
            co.preserveInvariance = YES;
            co.preprocessorMacros = AbMacros(@{ @"INV_POS" : @1 });
            mInvLib = [mDev newLibraryWithSource:Src() options:co error:&err];
         }
         id<MTLLibrary> lib = mInvLib;
         id<MTLFunction> rr = lib ? [lib newFunctionWithName:@"rr_vs"] : nil;
         if (!rr) { EngineFail(@"invariant shader", err); return false; }
         MTLRenderPipelineDescriptor* zp = [MTLRenderPipelineDescriptor new];
         zp.vertexFunction = rr;
         zp.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
         mPrePso = [mDev newRenderPipelineStateWithDescriptor:zp error:&err];
         MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
         pd.vertexFunction = rr; pd.fragmentFunction = mFsFn;
         pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
         pd.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
         pd.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;
         pd.colorAttachments[3].pixelFormat = MTLPixelFormatRGBA32Float;
         pd.colorAttachments[4].pixelFormat = MTLPixelFormatR32Uint;
         pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
         mPsoRunInv = [mDev newRenderPipelineStateWithDescriptor:pd error:&err];
         MTLRenderPipelineDescriptor* dd = [MTLRenderPipelineDescriptor new];
         dd.vertexFunction = rr; dd.fragmentFunction = mFsDirFn;
         dd.colorAttachments[0].pixelFormat = mFmt;
         dd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
         mPsoRunDirInv = [mDev newRenderPipelineStateWithDescriptor:dd error:&err];
         if (!mPrePso || !mPsoRunInv || !mPsoRunDirInv) EngineFail(@"invariant pipelines", err);
         return mPrePso && mPsoRunInv && mPsoRunDirInv;
      }
      bool mVisValid = false; bool mVisFogValid = false; int mVisW = 0, mVisH = 0; // mVis holds the last Render's mask at this size
      id<MTLTexture> mVis = nil, mVisD = nil; // half-res RT shadow mask (4 lights) and its distance guide
      id<MTLTexture> mVisF = nil, mVisE = nil, mFogNone = nil; // mVisE (row 5.6): the fog's fill on surfaces
      id<MTLTexture> mVisFP = nil, mVisEP = nil, mVisDP = nil; // previous-frame fog history when lightFollows is on
      // row 5.4: half-res fog (in-scatter, transmittance); 1x1 stand-in when off
      id<MTLTexture> FogNone()
      {
         if (!mFogNone)
         {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:1 height:1 mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead;
            mFogNone = [mDev newTextureWithDescriptor:d];
         }
         return mFogNone;
      }
      id<MTLTexture> mDepth = nil;
      id mFx = nil;                     // row 8.4: id<MTLFXTemporalScaler> (macOS 13+)
      id<MTLTexture> mFxMotion = nil;
      int mFxW = 0, mFxH = 0, mFxOW = 0, mFxOH = 0;
      MTLPixelFormat mFxFmt = MTLPixelFormatInvalid;
      id<MTLRenderPipelineState> mDofPso = nil;
      MTLPixelFormat mDofFmt = MTLPixelFormatInvalid;
      id<MTLTexture> mDofSrc = nil;
      id<MTLTexture> mShadowTex = nil;
      NSMutableArray<id<MTLAccelerationStructure>>* mBlas = nil;
      id<MTLAccelerationStructure> mTlas = nil;
      id<MTLBuffer> mTlasScratch = nil, mRefitScratch = nil;
      id<MTLBuffer> mLcBuf = nil;     // the path tracer's light cache (kLcSlots)
      std::vector<char> mBlasGone;    // all its copies are merged: mBlasNone stands in (DropMerged)
      id<MTLAccelerationStructure> mBlasNone = nil;
      std::vector<char> mBlasRefit;   // built so that it can be refitted
      std::vector<char> mBlasDirty;   // vertices moved in place; refit before the next instance build
      // Merged still copies (BuildMerged): mMgList the instances in structure order, mMgSet each structure's stretch of
      // it. mTlasSrc: the instance behind each ray record; mTlasLink: see recOf. The TLAS is rebuilt only when its key changes.
      const long long kMergeTris = [] {
         if (const char* e = std::getenv("INFINITE_ENGINE_MERGE_TRIS")) return std::atoll(e);
         unsigned long long mem = 8ull << 30;
         size_t len = sizeof(mem);
         sysctlbyname("hw.memsize", &mem, &len, nullptr, 0);
         return mem <= (8ull << 30) ? 2000000LL : 10000000LL;
      }();
      const long long kMergeChunk = [] { const char* e = std::getenv("INFINITE_ENGINE_MERGE_CHUNK"); return e ? std::atoll(e) : 3000000LL; }();
      std::vector<int> mTlasSrc, mMgList;
      std::vector<uint32_t> mTlasLink;
      std::vector<Merged> mMgSet;
      NSMutableArray<id<MTLAccelerationStructure>>* mMgBlas = nil;
      uint64_t mMgKey = 0, mTlasKey = 0, mMgCand = 0;
      std::vector<float> mWasModel;   // each instance's matrix at the last build, and for how long it counts as moving
      std::vector<int> mMovedFor;
      uint64_t mMovedGen = 0;
      uint64_t mMeshGen = 1;
      bool mTlasValid = false;
      id<MTLFunction> mFsFn = nil;
      id<MTLArgumentEncoder> mArgEnc = nil;
      id<MTLBuffer> mArgBuf = nil;
      id<MTLAccelerationStructure> mArgTlas = nil;
      id<MTLRenderPipelineState> mShPso = nil, mShPsoRun = nil, mPsoRun = nil, mPsoRunDir = nil, mPsoRunDirLite = nil;
      id<MTLBuffer> mInstBuf = nil;
      // One draw: `count` copies of one mesh and material, listed in mWhoBuf from `at` on; `first` is one of them.
      struct Run { uint32_t first, count, at; };
      std::vector<Run> mRuns;
      std::vector<std::pair<uint32_t, uint32_t>> mSpans;   // the same, as neighbours in the instance list
      id<MTLBuffer> mWhoBuf = nil;

      // Every instance's InstU into one buffer, cut into runs of one mesh and one material (instanced copies come in
      // as consecutive instances), so 20,000 copies are a handful of draws instead of 20,000.
      void BuildRuns(const engine::Frame& fr)
      {
         const NSUInteger len = std::max<NSUInteger>(fr.instances.size() * sizeof(InstU), 16);
         if (!mInstBuf || mInstBuf.length < len)
            mInstBuf = [mDev newBufferWithLength:len * 2 options:MTLResourceStorageModeShared];
         BuildRunRecords(fr, (int)mMeshes.size(), (InstU*)mInstBuf.contents, mSpans);
         const NSUInteger whoLen = std::max<NSUInteger>(fr.instances.size() * 4, 16);
         if (!mWhoBuf || mWhoBuf.length < whoLen)
            mWhoBuf = [mDev newBufferWithLength:whoLen * 2 options:MTLResourceStorageModeShared];
         uint32_t* who = (uint32_t*)mWhoBuf.contents;
         mRuns.clear();
         uint32_t at = 0;
         auto list = [&](const std::pair<uint32_t, uint32_t>& s) { for (uint32_t k = 0; k < s.second; k++) who[at++] = s.first + k; };
         // Far copies take their mesh by distance, so near and far ones alternate: a scatter's spans of one mesh go together.
         std::vector<std::vector<uint32_t>> kin(mMeshes.size());
         for (size_t i = 0; i < mSpans.size();)
         {
            const engine::Instance& a = fr.instances[mSpans[i].first];
            size_t end = i + 1;
            if (a.farCopy)
               while (end < mSpans.size() && fr.instances[mSpans[end].first].farCopy && fr.instances[mSpans[end].first].copyGroup == a.copyGroup) end++;
            for (size_t k = i; k < end; k++) kin[fr.instances[mSpans[k].first].mesh].push_back((uint32_t)k);
            for (size_t k = i; k < end; k++)
            {
               std::vector<uint32_t>& same = kin[fr.instances[mSpans[k].first].mesh];
               if (same.empty())
                  continue;
               Run r = { mSpans[same[0]].first, 0, at };
               for (uint32_t s : same) list(mSpans[s]);
               r.count = at - r.at;
               mRuns.push_back(r);
               same.clear();
            }
            i = end;
         }
      }
      id<MTLRenderPipelineState> mResPso = nil, mPsoDir = nil, mPsoBatch = nil, mPsoBatchMrt = nil, mPsoPt = nil, mPsoPtMrt = nil;
      id<MTLComputePipelineState> mCullPso = nil, mArgsPso = nil;
      struct BatchGpu { id<MTLBuffer> models = nil, visMesh = nil, visPt = nil, cnt = nil, argsMesh = nil, argsPt = nil; NSUInteger cap = 0; };
      std::vector<BatchGpu> mBatchGpu;
      id<MTLTexture> mHdr = nil, mGiT = nil, mRefl = nil, mHist[2] = { nil, nil }, mRHist[2] = { nil, nil }, mNz = nil, mAt[2] = { nil, nil };
      id<MTLRenderPipelineState> mAtPso = nil, mCompPso = nil, mTrPso = nil;
      id<MTLTexture> mTr[2] = { nil, nil }; // half-res trace: GI irradiance, reflection radiance
      int mHistCur = 0; bool mHistValid = false, mRValid = false; float mLastVP[16] = {};
      // B1, B2: what the light history needs to follow the picture.
      id<MTLTexture> mNzP = nil, mId = nil;
      id<MTLBuffer> mToPrev = nil;                       // per instance: this frame's place to last frame's
      std::vector<std::array<float, 16>> mPrevModel; std::vector<int> mPrevMesh;
      bool mAnyMoved = false, mFollowed = false; float mLastEye[4] = {};
      static constexpr int kLightNews = 30;
      uint64_t mLightKey = 0; bool mShapeNews = false; int mLightNews = 0;        // frames left in which the history is questioned
      id<MTLTexture> SameAs(id<MTLTexture> t)
      {
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:t.pixelFormat width:t.width height:t.height mipmapped:NO];
         d.usage = t.usage; d.storageMode = t.storageMode;
         return [mDev newTextureWithDescriptor:d];
      }
      // The world's light memory (B3): 20 MB while light follows, a stub otherwise. A fresh one starts empty.
      static constexpr uint32_t kWlSlots = 1u << 19, kWlCalm = 512, kWlQuick = 48, kWlKeep = 240;
      id<MTLBuffer> mWlBuf = nil; id<MTLComputePipelineState> mWlPso = nil;
      void LightMemory(bool on)
      {
         const NSUInteger len = on ? (NSUInteger)kWlSlots * 40 : 64;
         if (mWlBuf && mWlBuf.length == len) return;
         mWlBuf = [mDev newBufferWithLength:len options:MTLResourceStorageModeShared]; // new shared memory comes zeroed
      }
      void FollowMotion(const engine::Frame& fr, bool on)
      {
         mAnyMoved = false;
         const size_t n = fr.instances.size();
         if (!mToPrev || (on && mToPrev.length < n * 64))
            mToPrev = [mDev newBufferWithLength:std::max<size_t>(on ? n * 128 : 64, 64) options:MTLResourceStorageModeShared];
         if (!on) { mPrevModel.clear(); mPrevMesh.clear(); mLightNews = 0; mLightKey = 0; return; }
         const bool known = mPrevModel.size() == n;
         uint64_t key = 1469598103934665603ull;
         float* out = (float*)mToPrev.contents;
         if (known)
            for (size_t i = 0; i < n && !mAnyMoved; i++)
               mAnyMoved = mPrevMesh[i] == fr.instances[i].mesh && std::memcmp(mPrevModel[i].data(), fr.instances[i].model, 64) != 0;
         static const float kId[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
         for (size_t i = 0; i < n; i++)
         {
            const engine::Instance& in = fr.instances[i];
            HMix(key, in.model, 64); HMix(key, &in.mesh, 4); HMix(key, in.baseSrgb, 12); HMix(key, &in.metallic, 4); HMix(key, in.emission, 12);
            HMix(key, &in.transmission, 4); HMix(key, &in.opacity, 4);
            if (!mAnyMoved) continue;
            float inv[16];
            float* o = out + i * 16;
            std::memcpy(o, kId, 64);
            if (mPrevMesh[i] == in.mesh && std::memcmp(mPrevModel[i].data(), in.model, 64) != 0 && Inv4(in.model, inv))
               for (int c = 0; c < 4; c++)
                  for (int k = 0; k < 4; k++)
                     o[c * 4 + k] = mPrevModel[i][k] * inv[c * 4] + mPrevModel[i][4 + k] * inv[c * 4 + 1] + mPrevModel[i][8 + k] * inv[c * 4 + 2] + mPrevModel[i][12 + k] * inv[c * 4 + 3];
         }
         for (const engine::Light& l : fr.lights)
         {
            const int ty = (int)l.type;
            HMix(key, &ty, 4); HMix(key, l.vec, 12); HMix(key, l.aim, 12); HMix(key, l.colorSrgb, 12); HMix(key, &l.intensity, 4); HMix(key, &l.spotAngleDeg, 4);
         }
         HMix(key, fr.ambientSrgb, 12); HMix(key, &fr.envIntensity, 4); HMix(key, &fr.envRotationRad, 4); HMix(key, &fr.envRev, 8);
         if (std::exchange(mShapeNews, false)) HMix(key, &fr.frameIndex, sizeof(fr.frameIndex)); // a mesh changed shape
         if (known || mLightKey) mLightNews = key != mLightKey ? kLightNews : std::max(0, mLightNews - 1);
         mLightKey = key;
         mPrevModel.resize(n); mPrevMesh.resize(n);
         for (size_t i = 0; i < n; i++) { std::memcpy(mPrevModel[i].data(), fr.instances[i].model, 64); mPrevMesh[i] = fr.instances[i].mesh; }
      }
      bool Targets(int w, int h)
      {
         if (mHdr && (int)mHdr.width == w && (int)mHdr.height == h)
            return true;
         MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
         d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
         d.storageMode = MTLStorageModePrivate;
         mHdr = [mDev newTextureWithDescriptor:d]; mGiT = [mDev newTextureWithDescriptor:d];
         mHist[0] = [mDev newTextureWithDescriptor:d]; mHist[1] = [mDev newTextureWithDescriptor:d];
         mRefl = [mDev newTextureWithDescriptor:d]; mRHist[0] = [mDev newTextureWithDescriptor:d]; mRHist[1] = [mDev newTextureWithDescriptor:d];
         mAt[0] = [mDev newTextureWithDescriptor:d]; mAt[1] = [mDev newTextureWithDescriptor:d];
         d.pixelFormat = MTLPixelFormatRGBA32Float; // guides at full float: tr_fs rebuilds the position from the distance
         mNz = [mDev newTextureWithDescriptor:d]; mNzP = nil; // the second guide is made when the light first follows
         d.pixelFormat = MTLPixelFormatR32Uint; mId = [mDev newTextureWithDescriptor:d];
         d.pixelFormat = MTLPixelFormatRGBA16Float; d.width = (w + 1) / 2; d.height = (h + 1) / 2;
         mTr[0] = [mDev newTextureWithDescriptor:d]; mTr[1] = [mDev newTextureWithDescriptor:d];
         d.pixelFormat = MTLPixelFormatRGBA8Unorm; mVis = [mDev newTextureWithDescriptor:d];
         d.pixelFormat = MTLPixelFormatRG32Float; mVisD = [mDev newTextureWithDescriptor:d];
         d.pixelFormat = MTLPixelFormatRGBA16Float; mVisF = [mDev newTextureWithDescriptor:d]; mVisE = [mDev newTextureWithDescriptor:d];
         mHistValid = false; mRValid = false; mVisFogValid = false;
         mVisFP = nil; mVisEP = nil; mVisDP = nil;
         return mHdr && mGiT && mHist[0] && mHist[1] && mRefl && mRHist[0] && mRHist[1] && mNz && mId && mAt[0] && mAt[1] && mTr[0] && mTr[1] && mVis && mVisD && mVisF && mVisE;
      }
      MTLPixelFormat mFmt = MTLPixelFormatInvalid;
      std::vector<Gpu> mMeshes;
   };

   class MetalDevice final : public Device
   {
   public:
      MetalDevice()
      {
         mDev = MTLCreateSystemDefaultDevice();
         if (mDev)
            mQueue = [mDev newCommandQueue];
      }
      bool Ok() const { return mDev != nil && mQueue != nil; }
      std::string Name() const override { return std::string("Metal: ") + [mDev.name UTF8String]; }
      std::unique_ptr<SharedImage> CreateSharedImage(int w, int h, Format fmt) override
      {
         NSError* err = nil;
         const int which = fmt == Format::RGBA16F ? 1 : 0;
         if (mImgPso[which]) // compiled for an earlier image of this format
         {
            auto img = std::make_unique<MetalImage>(mDev, mQueue, mImgPso[which], w, h, fmt);
            return img->Ok() ? std::unique_ptr<SharedImage>(std::move(img)) : nullptr;
         }
         id<MTLLibrary> lib = [mDev newLibraryWithSource:kTestShader options:nil error:&err];
         if (!lib)
            return nullptr;
         MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
         pd.vertexFunction = [lib newFunctionWithName:@"tri_vs"];
         pd.fragmentFunction = [lib newFunctionWithName:@"tri_fs"];
         pd.colorAttachments[0].pixelFormat = fmt == Format::RGBA16F ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm;
         id<MTLRenderPipelineState> pso = [mDev newRenderPipelineStateWithDescriptor:pd error:&err];
         if (!pso)
            return nullptr;
         mImgPso[which] = pso;
         auto img = std::make_unique<MetalImage>(mDev, mQueue, pso, w, h, fmt);
         return img->Ok() ? std::unique_ptr<SharedImage>(std::move(img)) : nullptr;
      }

      std::unique_ptr<RasterRenderer> CreateRasterRenderer() override
      {
         auto r = std::make_unique<MetalRaster>(mDev, mQueue);
         return r->Ok() ? std::unique_ptr<RasterRenderer>(std::move(r)) : nullptr;
      }

      bool RunFieldPixel(const std::string& msl, int w, int h, const std::vector<float>& slots, const float* bankInit,
                         std::vector<float>& px, std::string& err) override
      {
         @autoreleasepool
         {
            MTLCompileOptions* co = [MTLCompileOptions new];
            co.fastMathEnabled = YES; // as GL on macOS: precise sin turns the fract(sin(x) * 43758) hashes into other noise
            NSError* e = nil;
            id<MTLLibrary> lib = [mDev newLibraryWithSource:[NSString stringWithUTF8String:msl.c_str()] options:co error:&e];
            if (!lib)
            {
               err = e ? [[e localizedDescription] UTF8String] : "Metal compile failed";
               return false;
            }
            if (w <= 0 || h <= 0)
               return true;
            MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = [lib newFunctionWithName:@"fld_vs"];
            pd.fragmentFunction = [lib newFunctionWithName:@"fld_fs"];
            pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
            id<MTLRenderPipelineState> pso = [mDev newRenderPipelineStateWithDescriptor:pd error:&e];
            if (!pso)
            {
               err = e ? [[e localizedDescription] UTF8String] : "Metal pipeline failed";
               return false;
            }
            MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                                          width:w height:h mipmapped:NO];
            td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            td.storageMode = MTLStorageModeShared;
            id<MTLTexture> out = [mDev newTextureWithDescriptor:td];
            id<MTLTexture> bank = [mDev newTextureWithDescriptor:td];
            std::vector<float> fill((size_t)w * h * 4);
            for (size_t i = 0; i < fill.size(); i++)
               fill[i] = bankInit ? bankInit[i & 3] : 0.0f;
            [bank replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:fill.data() bytesPerRow:(NSUInteger)w * 16];
            MTLTextureDescriptor* sd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                          width:1 height:1 mipmapped:NO];
            id<MTLTexture> black = [mDev newTextureWithDescriptor:sd];
            const uint8_t zero[4] = { 0, 0, 0, 0 };
            [black replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:zero bytesPerRow:4];

            MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = out;
            rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
            id<MTLCommandBuffer> cb = [mQueue commandBuffer];
            id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
            [enc setRenderPipelineState:pso];
            std::vector<float> u = slots;
            if (u.empty())
               u.assign(4, 0.0f);
            [enc setFragmentBytes:u.data() length:u.size() * sizeof(float) atIndex:0];
            [enc setFragmentTexture:black atIndex:0];
            [enc setFragmentTexture:bank atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [enc endEncoding];
            [cb commit];
            WaitChecked(cb, __func__);
            if (cb.status != MTLCommandBufferStatusCompleted)
            {
               err = "Metal command buffer failed";
               return false;
            }
            px.resize((size_t)w * h * 4);
            [out getBytes:px.data() bytesPerRow:(NSUInteger)w * 16 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
            return true;
         }
      }

   private:
      id<MTLDevice> mDev = nil;
      id<MTLCommandQueue> mQueue = nil;
      id<MTLRenderPipelineState> mImgPso[2] = { nil, nil }; // SharedImage's test triangle, by format
   };
}

std::unique_ptr<Device> CreateDevice()
{
#if defined(INFINITE_VULKAN) && defined(__arm64__)
   // Row 9.3: INFINITE_RHI=vulkan picks the Vulkan backend (MoltenVK here); no Metal fallback, so a failure shows.
   if (const char* r = getenv("INFINITE_RHI"); r && std::string(r) == "vulkan")
      return CreateVulkanDevice();
#endif
   auto d = std::make_unique<MetalDevice>();
   return d->Ok() ? std::unique_ptr<Device>(std::move(d)) : nullptr;
}
}
