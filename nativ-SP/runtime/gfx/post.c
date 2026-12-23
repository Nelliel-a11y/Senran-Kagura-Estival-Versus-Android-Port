/*
 * Present-time post-processing on the finished frame (window.c's present loop): FXAA 3.11 (the quality
 * variant) at the frame's own resolution -- before any downsampling, so its edge search sees the real
 * pixels -- then AMD's Contrast Adaptive Sharpening at the window's output resolution, after the
 * downscale, to give back the crispness a supersampled image loses on the way down.
 *
 *   settings "post_aa"  0 | 1 | 2 (default 1) FXAA; 2 = fast FXAA (higher early-out threshold,
 *                     edge walk capped at 5 steps: cheaper, a little more aliasing on long edges)
 *                     (RECOMP_POST_AA wins, same values)
 *   settings "sharpen"  0..1  (default 0.35) CAS strength  (0 = off; a saved in-game value wins over
 *                     RECOMP_SHARPEN, which is only the Setup/preset default -- Senran v12; headless: env wins)
 *   settings "post_fast"    0 | 1 (default 0, Senran v84) CAS/Smart Enhance at the frame's
 *                     render resolution instead of the window's, then a bilinear blit up:
 *                     ~19% fewer CAS taps at 2x/2400x1080, slightly softer/different
 *                     sharpening. Optional labelled GPU saving; off = v83 picture.
 *                     RECOMP_POST_FAST wins when set.
 *   RECOMP_FXAA_TEXELFETCH=0 (Senran v86, default on) restores the filtered neighbour taps;
 *                     on, the centre/8 neighbours (exact texel centres in both FXAA passes,
 *                     pitch included) are texelFetch with clamped coordinates -- identical
 *                     texels, no filter unit; the edge walk and final tap stay bilinear.
 *   RECOMP_CAS_DONT_CARE=0 (Senran v86, default on) restores LOADOP_CLEAR on the CAS pass;
 *                     on, a CAS viewport covering the whole destination exactly (no pillars)
 *                     loads DONT_CARE instead -- the triangle writes every pixel either way.
 *   RECOMP_CAS_QUAD=1 (Senran v88; v89 default OFF -- device log showed window +1.0 ms vs v87) selects quad tap-sharing; 0 = 9-tap CAS;
 *                     on, a full-cover even-sized direct-to-swapchain CAS pass (no pillars,
 *                     not the represent cache, not Post cepat) fetches 4 taps/pixel and
 *                     shares the other 5 across the 2x2 quad by subgroup quad swap
 *                     (shaders/cas_quad.frag) -- identical tap positions and maths.
 *                     Vulkan only (no MSL twin; Metal keeps cas_fs); creation failure
 *                     logs once and falls back to the 9-tap pipeline.
 *   settings "lean_present" 0 | 1 (default 0, Senran v81 Lowest) bypasses the full-screen CAS /
 *                     Smart Enhance / sharpen pass entirely; FXAA (post_aa) still runs, fused into
 *                     capture where possible, then a plain bilinear blit. Saved sharpen/Smart
 *                     Enhance values are kept and return when lean_present is turned off.
 *
 * post_present_blend is frame generation's interpolated frame (window.c: settings "framegen" /
 * RECOMP_FRAMEGEN): prev and curr mixed 50/50 at the frame's own resolution, then presented through
 * exactly the post_present path below (FXAA/CAS once, on the blend; the host HUD/touch markers are
 * drawn by window.c after this, so they never ghost). Its GLSL twin has no shaders/blend.frag yet --
 * the source is in the comment at blend_fs below and its SPIR-V is hand-appended to vk_shaders.h
 * (vk_blend_frag), which shaders/build.sh would drop on a regenerate until blend.frag exists.
 *
 * The shaders are Metal Shading Language here, with SPIR-V twins for Vulkan (runtime/gfx/shaders/post.vert,
 * fxaa.frag, cas.frag, cas_quad.frag, compiled into vk_shaders.h by shaders/build.sh; a change to one
 * side is made to the other, cas_quad.frag excepted -- Vulkan-only, above). Both passes are written
 * from the published algorithms (Lottes'
 * FXAA 3.11, AMD FidelityFX CAS), not copied code.
 */
#include <SDL3/SDL.h>
#include "vk_shaders.h"   /* the post shaders' SPIR-V twins, for Vulkan */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
SDL_GPUGraphicsPipeline *gfx_pipeline_create(SDL_GPUDevice *device, const SDL_GPUGraphicsPipelineCreateInfo *info);   /* gfx_gpu.c: depth clip where the GPU has no depthClamp */

int settings_int(const char *key, int def);
double settings_float(const char *key, double def);
int settings_has(const char *key);

static const char post_msl[] =
	"#include <metal_stdlib>\n"
	"using namespace metal;\n"
	"struct VOut { float4 pos [[position]]; };\n"
	"vertex VOut post_vs(uint vid [[vertex_id]]) { float2 p = float2((vid << 1) & 2, vid & 2); VOut o; o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0); return o; }\n"
	"struct PostU { float2 rcp; float2 origin; float4 k; };\n"   /* k.x: sharpness (CAS) / mix factor (blend); k.y: fast FXAA (post_aa=2) / CAS brightness; k.zw: CAS saturation/contrast (Senran v42 Smart Enhance) */
	"static float lum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }\n"
	"static float3 tap(texture2d<float> t, sampler s, float2 uv) { return t.sample(s, uv, level(0.0)).rgb; }\n"
	/* FXAA 3.11 quality: local contrast test, edge direction, a walk along the edge in both directions to
	 * its ends, then a blend across the edge by how far this pixel is from the nearer end (and a subpixel
	 * term for single-pixel features) */
	"fragment float4 fxaa_fs(VOut in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant PostU &u [[buffer(0)]]) {\n"
	"  float2 r = u.rcp, uv = (in.pos.xy - u.origin) * r;\n"
	"  float3 cM = tap(t, s, uv); float lM = lum(cM);\n"
	"  float lN = lum(tap(t, s, uv + float2(0.0, -r.y))), lS = lum(tap(t, s, uv + float2(0.0, r.y)));\n"
	"  float lE = lum(tap(t, s, uv + float2(r.x, 0.0))), lW = lum(tap(t, s, uv + float2(-r.x, 0.0)));\n"
	"  float lMin = min(lM, min(min(lN, lS), min(lE, lW))), lMax = max(lM, max(max(lN, lS), max(lE, lW))), range = lMax - lMin;\n"
	"  if (range < (u.k.y > 0.5 ? max(0.0625, lMax * 0.25) : max(0.0312, lMax * 0.125))) return float4(cM, 1.0);\n"   /* fast (k.y, post_aa=2): twice the contrast to bother */
	"  float lNW = lum(tap(t, s, uv + float2(-r.x, -r.y))), lNE = lum(tap(t, s, uv + float2(r.x, -r.y)));\n"
	"  float lSW = lum(tap(t, s, uv + float2(-r.x, r.y))), lSE = lum(tap(t, s, uv + float2(r.x, r.y)));\n"
	"  float lNS = lN + lS, lWE = lW + lE;\n"
	"  float eH = abs(-2.0 * lW + lNW + lSW) + abs(-2.0 * lM + lNS) * 2.0 + abs(-2.0 * lE + lNE + lSE);\n"
	"  float eV = abs(-2.0 * lN + lNW + lNE) + abs(-2.0 * lM + lWE) * 2.0 + abs(-2.0 * lS + lSW + lSE);\n"
	"  bool horz = eH >= eV;\n"
	"  float l1 = horz ? lN : lW, l2 = horz ? lS : lE, g1 = l1 - lM, g2 = l2 - lM;\n"
	"  bool steep1 = abs(g1) >= abs(g2); float gS = 0.25 * max(abs(g1), abs(g2));\n"
	"  float stepL = horz ? r.y : r.x, lAvg;\n"
	"  if (steep1) { stepL = -stepL; lAvg = 0.5 * (l1 + lM); } else lAvg = 0.5 * (l2 + lM);\n"
	"  float2 cuv = uv; if (horz) cuv.y += stepL * 0.5; else cuv.x += stepL * 0.5;\n"
	"  float2 off = horz ? float2(r.x, 0.0) : float2(0.0, r.y), uv1 = cuv - off, uv2 = cuv + off;\n"
	"  float e1 = lum(tap(t, s, uv1)) - lAvg, e2 = lum(tap(t, s, uv2)) - lAvg;\n"
	"  bool r1 = abs(e1) >= gS, r2 = abs(e2) >= gS;\n"
	"  const float Q[12] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0 };\n"
	"  if (!r1) uv1 -= off; if (!r2) uv2 += off;\n"
	"  for (int i = 2, cap = u.k.y > 0.5 ? 5 : 12; i < cap && !(r1 && r2); i++) {\n"   /* fast: the walk stops at 5 steps */
	"    if (!r1) { e1 = lum(tap(t, s, uv1)) - lAvg; r1 = abs(e1) >= gS; if (!r1) uv1 -= off * Q[i]; }\n"
	"    if (!r2) { e2 = lum(tap(t, s, uv2)) - lAvg; r2 = abs(e2) >= gS; if (!r2) uv2 += off * Q[i]; }\n"
	"  }\n"
	"  float d1 = horz ? uv.x - uv1.x : uv.y - uv1.y, d2 = horz ? uv2.x - uv.x : uv2.y - uv.y;\n"
	"  bool dir1 = d1 < d2; float dF = min(d1, d2), thick = max(d1 + d2, 1e-6);\n"
	"  float pOff = -dF / thick + 0.5;\n"
	"  bool smaller = lM < lAvg, right = ((dir1 ? e1 : e2) < 0.0) != smaller;\n"
	"  float fOff = right ? pOff : 0.0;\n"
	"  float lAll = (1.0 / 12.0) * (2.0 * (lNS + lWE) + lNW + lNE + lSW + lSE);\n"
	"  float sp = clamp(abs(lAll - lM) / range, 0.0, 1.0); sp = (-2.0 * sp + 3.0) * sp * sp;\n"
	"  fOff = max(fOff, sp * sp * 0.75);\n"
	"  float2 fuv = uv; if (horz) fuv.y += fOff * stepL; else fuv.x += fOff * stepL;\n"
	"  return float4(tap(t, s, fuv), 1.0);\n"
	"}\n"
	/* Senran v86 texelFetch twin of fxaa_fs (shaders/fxaa.frag FXAA_TEXELFETCH): centre/neighbours
	 * by read() with clamped coordinates, walk/final tap bilinear as before */
	"static float3 ntap(texture2d<float> t, int2 tc, int2 off, int2 sz) { return t.read(uint2(clamp(tc + off, int2(0), sz - 1))).rgb; }\n"
	"fragment float4 fxaa_fs_fetch(VOut in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant PostU &u [[buffer(0)]]) {\n"
	"  float2 r = u.rcp, uv = (in.pos.xy - u.origin) * r;\n"
	"  int2 sz = int2(t.get_width(), t.get_height()); int2 tc = int2(floor(uv * float2(sz)));\n"
	"  float3 cM = ntap(t, tc, int2(0, 0), sz); float lM = lum(cM);\n"
	"  float lN = lum(ntap(t, tc, int2(0, -1), sz)), lS = lum(ntap(t, tc, int2(0, 1), sz));\n"
	"  float lE = lum(ntap(t, tc, int2(1, 0), sz)), lW = lum(ntap(t, tc, int2(-1, 0), sz));\n"
	"  float lMin = min(lM, min(min(lN, lS), min(lE, lW))), lMax = max(lM, max(max(lN, lS), max(lE, lW))), range = lMax - lMin;\n"
	"  if (range < (u.k.y > 0.5 ? max(0.0625, lMax * 0.25) : max(0.0312, lMax * 0.125))) return float4(cM, 1.0);\n"
	"  float lNW = lum(ntap(t, tc, int2(-1, -1), sz)), lNE = lum(ntap(t, tc, int2(1, -1), sz));\n"
	"  float lSW = lum(ntap(t, tc, int2(-1, 1), sz)), lSE = lum(ntap(t, tc, int2(1, 1), sz));\n"
	"  float lNS = lN + lS, lWE = lW + lE;\n"
	"  float eH = abs(-2.0 * lW + lNW + lSW) + abs(-2.0 * lM + lNS) * 2.0 + abs(-2.0 * lE + lNE + lSE);\n"
	"  float eV = abs(-2.0 * lN + lNW + lNE) + abs(-2.0 * lM + lWE) * 2.0 + abs(-2.0 * lS + lSW + lSE);\n"
	"  bool horz = eH >= eV;\n"
	"  float l1 = horz ? lN : lW, l2 = horz ? lS : lE, g1 = l1 - lM, g2 = l2 - lM;\n"
	"  bool steep1 = abs(g1) >= abs(g2); float gS = 0.25 * max(abs(g1), abs(g2));\n"
	"  float stepL = horz ? r.y : r.x, lAvg;\n"
	"  if (steep1) { stepL = -stepL; lAvg = 0.5 * (l1 + lM); } else lAvg = 0.5 * (l2 + lM);\n"
	"  float2 cuv = uv; if (horz) cuv.y += stepL * 0.5; else cuv.x += stepL * 0.5;\n"
	"  float2 off = horz ? float2(r.x, 0.0) : float2(0.0, r.y), uv1 = cuv - off, uv2 = cuv + off;\n"
	"  float e1 = lum(tap(t, s, uv1)) - lAvg, e2 = lum(tap(t, s, uv2)) - lAvg;\n"
	"  bool r1 = abs(e1) >= gS, r2 = abs(e2) >= gS;\n"
	"  const float Q[12] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0 };\n"
	"  if (!r1) uv1 -= off; if (!r2) uv2 += off;\n"
	"  for (int i = 2, cap = u.k.y > 0.5 ? 5 : 12; i < cap && !(r1 && r2); i++) {\n"
	"    if (!r1) { e1 = lum(tap(t, s, uv1)) - lAvg; r1 = abs(e1) >= gS; if (!r1) uv1 -= off * Q[i]; }\n"
	"    if (!r2) { e2 = lum(tap(t, s, uv2)) - lAvg; r2 = abs(e2) >= gS; if (!r2) uv2 += off * Q[i]; }\n"
	"  }\n"
	"  float d1 = horz ? uv.x - uv1.x : uv.y - uv1.y, d2 = horz ? uv2.x - uv.x : uv2.y - uv.y;\n"
	"  bool dir1 = d1 < d2; float dF = min(d1, d2), thick = max(d1 + d2, 1e-6);\n"
	"  float pOff = -dF / thick + 0.5;\n"
	"  bool smaller = lM < lAvg, right = ((dir1 ? e1 : e2) < 0.0) != smaller;\n"
	"  float fOff = right ? pOff : 0.0;\n"
	"  float lAll = (1.0 / 12.0) * (2.0 * (lNS + lWE) + lNW + lNE + lSW + lSE);\n"
	"  float sp = clamp(abs(lAll - lM) / range, 0.0, 1.0); sp = (-2.0 * sp + 3.0) * sp * sp;\n"
	"  fOff = max(fOff, sp * sp * 0.75);\n"
	"  float2 fuv = uv; if (horz) fuv.y += fOff * stepL; else fuv.x += fOff * stepL;\n"
	"  return float4(tap(t, s, fuv), 1.0);\n"
	"}\n"
	/* CAS: each pixel pulled away from its 4 neighbours by a weight that shrinks where the local 3x3 range
	 * is already high (no ringing on hard edges) */
	"fragment float4 cas_fs(VOut in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant PostU &u [[buffer(0)]]) {\n"
	"  float2 r = u.rcp, uv = (in.pos.xy - u.origin) * r;\n"
	"  float3 a = tap(t, s, uv + float2(-r.x, -r.y)), b = tap(t, s, uv + float2(0.0, -r.y)), c = tap(t, s, uv + float2(r.x, -r.y));\n"
	"  float3 d = tap(t, s, uv + float2(-r.x, 0.0)), e = tap(t, s, uv), f = tap(t, s, uv + float2(r.x, 0.0));\n"
	"  float3 g = tap(t, s, uv + float2(-r.x, r.y)), h = tap(t, s, uv + float2(0.0, r.y)), i = tap(t, s, uv + float2(r.x, r.y));\n"
	"  half4 k = half4(u.k); float3 col = e;\n"   /* v89 twin of cas.frag mediump k */
	"  if (k.x != 0.0h) { float3 mn = min(min(min(d, e), min(f, b)), h), mx = max(max(max(d, e), max(f, b)), h);\n"
	"    mn += min(mn, min(min(a, c), min(g, i))); mx += max(mx, max(max(a, c), max(g, i)));\n"
	"    float3 amp = sqrt(clamp(min(mn, 2.0 - mx) * (1.0 / max(mx, float3(1e-5))), 0.0, 1.0));\n"
	"    float3 w = amp * float(k.x); col = (b * w + d * w + f * w + h * w + e) * (1.0 / (1.0 + 4.0 * w)); }\n"
	"  if (k.y != 0.0h || k.z != 1.0h || k.w != 1.0h) { col = (col - 0.5) * float(k.w) + 0.5 + float(k.y); col = mix(float3(lum(col)), col, float(k.z)); }\n"
	"  return float4(clamp(col, 0.0, 1.0), 1.0);\n"
	"}\n"
	/* framegen's interpolated frame: prev and curr mixed by k.x (0.5). GLSL twin (no shaders/blend.frag
	 * yet; compiled by hand into vk_shaders.h's vk_blend_frag -- see the file header):
	 *   layout(set = 2, binding = 0) uniform sampler2D t0;  layout(set = 2, binding = 1) uniform sampler2D t1;
	 *   layout(set = 3, binding = 0, std140) uniform PostU { vec2 rcp; vec2 origin; vec4 k; } u;
	 *   layout(location = 0) out vec4 o;
	 *   void main() { vec2 uv = (gl_FragCoord.xy - u.origin) * u.rcp;
	 *                 o = vec4(mix(textureLod(t0, uv, 0.0).rgb, textureLod(t1, uv, 0.0).rgb, u.k.x), 1.0); } */
	"fragment float4 blend_fs(VOut in [[stage_in]], texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]], sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]], constant PostU &u [[buffer(0)]]) {\n"
	"  float2 uv = (in.pos.xy - u.origin) * u.rcp;\n"
	"  return float4(mix(tap(t0, s0, uv), tap(t1, s1, uv), u.k.x), 1.0);\n"
	"}\n";

typedef struct { float rcp[2], origin[2], k[4]; } PostU;
static SDL_GPUShader *vs, *fs_fxaa, *fs_fxaa_fetch, *fs_cas, *fs_cas_quad, *fs_blend;   /* v86: fs_fxaa_fetch = texelFetch neighbours; v88: fs_cas_quad = quad tap-sharing, created lazily */
static SDL_GPUGraphicsPipeline *p_fxaa, *p_fxaa_fetch, *p_cas, *p_cas_cache, *p_cas_quad, *p_blend;   /* p_cas_cache: Senran v42 CAS into the RGBA8 represent cache */   /* p_blend: framegen only; its absence disables the blend, not FXAA/CAS */ static SDL_GPUTextureFormat cas_fmt = SDL_GPU_TEXTUREFORMAT_INVALID;
static SDL_GPUTextureFormat cas_quad_fmt = SDL_GPU_TEXTUREFORMAT_INVALID; static int cas_quad_dead;   /* v88: quad pipeline's format / creation failed or MSL (no twin): p_cas carries on */
static SDL_GPUSampler *smp;
static SDL_GPUTexture *aa_tex, *out_tex, *blend_tex, *cache_tex; static uint32_t cache_w, cache_h;
static float post_enh[3] = { 0, 1, 1 };   /* Senran v42 Smart Enhance: brightness, saturation, contrast (identity when off) */
static uint64_t cache_key; static float cache_rect[4], cache_sharp, cache_enh[3]; static unsigned n_post_cache_hit;
static uint32_t aa_w, aa_h, aa_l, out_w, out_h, blend_w, blend_h, blend_l;
static int broken;
static unsigned n_post_present, n_post_fxaa, n_post_fused, n_post_cas;
static unsigned n_post_fxaa_fetch, n_post_cas_dontcare, n_post_overlay, n_post_blend;   /* Senran v86 window-split counts */
static unsigned n_post_cas_quad, n_post_cas_quad_fallback;   /* Senran v88: direct CAS presents on the quad module / on 9-tap while RECOMP_CAS_QUAD on (pillar, odd size, unavailable) */
/* Senran v86: cumulative window-pass counts for gfx_gpu.c's gpu mem2 line
 * (presents, fxaa, fxaa-texelfetch, fxaa-fused-capture, cas, cas-dontcare,
 * cas-cache-hits, overlay-fused, framegen-blends). Counts, not fence marks:
 * splitting the window command buffer per pass would add submits. */
void post_window_stats(unsigned long long out[9]) {
	out[0] = n_post_present; out[1] = n_post_fxaa; out[2] = n_post_fxaa_fetch; out[3] = n_post_fused;
	out[4] = n_post_cas; out[5] = n_post_cas_dontcare; out[6] = n_post_cache_hit; out[7] = n_post_overlay; out[8] = n_post_blend;
}
static int fxaa_fetch_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FXAA_TEXELFETCH"); v = !(e && *e == '0'); } return v; }
static int cas_dontcare_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_CAS_DONT_CARE"); v = !(e && *e == '0'); } return v; }
static int cas_quad_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_CAS_QUAD"); v = e && atoi(e) != 0; } return v; }   /* vc217: default OFF as documented since v89 (was on when env unset; the APK env RECOMP_CAS_QUAD=0 hid it -- a build without that env would silently use the rejected quad module) */
/* v86: DONT_CARE only when the CAS viewport covers the destination exactly
 * (float equality: dx/dy/dw/dh are the present rect, swap_w/h its size);
 * pillars keep the CLEAR that blacks them. */
static SDL_GPULoadOp cas_load_op(float dx, float dy, float dw, float dh, uint32_t dst_w, uint32_t dst_h) {
	if (cas_dontcare_on() && dst_w && dst_h && dx == 0 && dy == 0 && dw == (float)dst_w && dh == (float)dst_h) { n_post_cas_dontcare++; return SDL_GPU_LOADOP_DONT_CARE; }
	return SDL_GPU_LOADOP_CLEAR;
}
/* vc217 (Vita TBDR lesson: never load/clear a tile you fully overwrite):
 * a present blit covering the swapchain exactly does not need its CLEAR --
 * every destination pixel is written by the blit. Pillars keep the CLEAR
 * that blacks them. Same kill switch as the CAS DONT_CARE. */
static SDL_GPULoadOp blit_load_op(float dx, float dy, float dw, float dh, uint32_t dst_w, uint32_t dst_h) {
	if (cas_dontcare_on() && dst_w && dst_h && dx == 0 && dy == 0 && dw == (float)dst_w && dh == (float)dst_h) return SDL_GPU_LOADOP_DONT_CARE;
	return SDL_GPU_LOADOP_CLEAR;
}
static void (*post_overlay_cb)(SDL_GPUCommandBuffer *, SDL_GPURenderPass *);
static int post_overlay_consumed, post_overlay_armed;
void post_set_overlay_cb(void (*cb)(SDL_GPUCommandBuffer *, SDL_GPURenderPass *)) { post_overlay_cb = cb; post_overlay_consumed = 0; post_overlay_armed = cb != 0; }
int post_overlay_was_consumed(void) { return post_overlay_consumed; }   /* Senran v25 counters */   /* a creation failed: say so once and fall back to the plain blit for the rest of the run */

static SDL_GPUShader *shader(SDL_GPUDevice *gpu, const char *entry, SDL_GPUShaderStage stage) {
	SDL_GPUShaderCreateInfo ci = {0};
	if (SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_MSL) {
		if (!strcmp(entry, "cas_quad_fs")) return NULL;   /* v88: no MSL twin; cas_quad_pipe never asks, this keeps the entry table honest */
		ci.code = (const Uint8 *)post_msl; ci.code_size = sizeof post_msl; ci.entrypoint = entry; ci.format = SDL_GPU_SHADERFORMAT_MSL;
	} else {   /* Vulkan: the SPIR-V twins (runtime/gfx/shaders/post.vert, fxaa.frag, cas.frag, cas_quad.frag; vk_shaders.h) */
		int v = !strcmp(entry, "post_vs"), f = !strcmp(entry, "fxaa_fs"), ff = !strcmp(entry, "fxaa_fs_fetch"), b = !strcmp(entry, "blend_fs"), q = !strcmp(entry, "cas_quad_fs");
		ci.code = (const Uint8 *)(v ? vk_post_vert : f ? vk_fxaa_frag : ff ? vk_fxaa_fetch_frag : b ? vk_blend_frag : q ? vk_cas_quad_frag : vk_cas_frag);
		ci.code_size = v ? sizeof vk_post_vert : f ? sizeof vk_fxaa_frag : ff ? sizeof vk_fxaa_fetch_frag : b ? sizeof vk_blend_frag : q ? sizeof vk_cas_quad_frag : sizeof vk_cas_frag;
		ci.entrypoint = "main"; ci.format = SDL_GPU_SHADERFORMAT_SPIRV;
	}
	ci.stage = stage;
	if (stage == SDL_GPU_SHADERSTAGE_FRAGMENT) { ci.num_samplers = !strcmp(entry, "blend_fs") ? 2 : 1; ci.num_uniform_buffers = 1; }
	return SDL_CreateGPUShader(gpu, &ci);
}
static SDL_GPUGraphicsPipeline *pipeline(SDL_GPUDevice *gpu, SDL_GPUShader *fs, SDL_GPUTextureFormat fmt) {
	SDL_GPUColorTargetDescription ct = { .format = fmt };
	SDL_GPUGraphicsPipelineCreateInfo pi = {0};
	pi.vertex_shader = vs; pi.fragment_shader = fs; pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE; pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pi.target_info.color_target_descriptions = &ct; pi.target_info.num_color_targets = 1;
	return gfx_pipeline_create(gpu, &pi);
}
static int setup(SDL_GPUDevice *gpu, SDL_GPUTextureFormat swap_fmt) {
	if (broken) return 0;
	if (!vs) {
		vs = shader(gpu, "post_vs", SDL_GPU_SHADERSTAGE_VERTEX); fs_fxaa = shader(gpu, "fxaa_fs", SDL_GPU_SHADERSTAGE_FRAGMENT); fs_cas = shader(gpu, "cas_fs", SDL_GPU_SHADERSTAGE_FRAGMENT);
		fs_fxaa_fetch = shader(gpu, "fxaa_fs_fetch", SDL_GPU_SHADERSTAGE_FRAGMENT);   /* v86; its failure only loses the fetch path */
		SDL_GPUSamplerCreateInfo sci = {0};
		sci.min_filter = sci.mag_filter = SDL_GPU_FILTER_LINEAR; sci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
		sci.address_mode_u = sci.address_mode_v = sci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		smp = SDL_CreateGPUSampler(gpu, &sci);
		if (vs && fs_fxaa) p_fxaa = pipeline(gpu, fs_fxaa, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
		if (vs && fs_fxaa_fetch) p_fxaa_fetch = pipeline(gpu, fs_fxaa_fetch, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
		if (fxaa_fetch_on() && !p_fxaa_fetch) SDL_Log("post: FXAA texelFetch unavailable (%s): filtered taps", SDL_GetError());
		if (!vs || !fs_fxaa || !fs_cas || !smp || !p_fxaa) { SDL_Log("post: FXAA/CAS unavailable (%s): plain blit", SDL_GetError()); broken = 1; return 0; }
	}
	if (swap_fmt != SDL_GPU_TEXTUREFORMAT_INVALID && cas_fmt != swap_fmt) {
		if (p_cas) SDL_ReleaseGPUGraphicsPipeline(gpu, p_cas);
		p_cas = pipeline(gpu, fs_cas, swap_fmt); cas_fmt = swap_fmt;
		if (!p_cas) { SDL_Log("post: CAS pipeline unavailable (%s): plain blit", SDL_GetError()); broken = 1; return 0; }
		if (!p_cas_cache) p_cas_cache = pipeline(gpu, fs_cas, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);   /* v42 represent cache target */
	}
	return 1;
}
/* Senran v88: the quad tap-sharing CAS pipeline, created on the first full-cover
 * even-sized direct present that can use it (present_tex's gate), not in setup --
 * pillar/cache/Post cepat runs never pay for it. NULL = use p_cas: env off, MSL
 * (no twin, silent), or creation failed (logged once; a format change retries
 * the pipeline, a shader failure is final). Never sets broken. */
static SDL_GPUGraphicsPipeline *cas_quad_pipe(SDL_GPUDevice *gpu, SDL_GPUTextureFormat fmt) {
	if (!cas_quad_on() || cas_quad_dead) return NULL;
	if (cas_quad_fmt == fmt) return p_cas_quad;   /* created -- or already failed -- for this format */
	if (p_cas_quad) { SDL_ReleaseGPUGraphicsPipeline(gpu, p_cas_quad); p_cas_quad = NULL; }
	if (!fs_cas_quad) {
		if (SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_MSL) { cas_quad_dead = 1; return NULL; }
		fs_cas_quad = shader(gpu, "cas_quad_fs", SDL_GPU_SHADERSTAGE_FRAGMENT);
		if (!fs_cas_quad) { SDL_Log("post: CAS quad shader unavailable (%s): 9-tap CAS", SDL_GetError()); cas_quad_dead = 1; return NULL; }
	}
	p_cas_quad = pipeline(gpu, fs_cas_quad, fmt); cas_quad_fmt = fmt;
	if (!p_cas_quad) SDL_Log("post: CAS quad pipeline unavailable (%s): 9-tap CAS", SDL_GetError());
	return p_cas_quad;
}
static SDL_GPUTexture *ensure(SDL_GPUDevice *gpu, SDL_GPUTexture **t, uint32_t *tw, uint32_t *th, uint32_t *tl, uint32_t w, uint32_t h, uint32_t levels) {
	if (*t && *tw == w && *th == h && (!tl || *tl == levels)) return *t;
	if (*t) SDL_ReleaseGPUTexture(gpu, *t);
	SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
		.width = w, .height = h, .layer_count_or_depth = 1, .num_levels = levels, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	*t = SDL_CreateGPUTexture(gpu, &ci); *tw = w; *th = h; if (tl) *tl = levels;
	return *t;
}
static SDL_GPUGraphicsPipeline *fxaa_pipe(void) {   /* Senran v86 */
	if (fxaa_fetch_on() && p_fxaa_fetch) { n_post_fxaa_fetch++; return p_fxaa_fetch; }
	return p_fxaa;
}
static void pass_uv(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, SDL_GPULoadOp load, SDL_GPUGraphicsPipeline *p, SDL_GPUTexture *src,
                 float vx, float vy, float vw, float vh, float sharp, float fast, float rcp_x, float rcp_y, float org_x, float org_y,
                 uint32_t dst_w, uint32_t dst_h) {
	SDL_GPUColorTargetInfo ct = { .texture = dst, .load_op = load, .store_op = SDL_GPU_STOREOP_STORE, .clear_color = { 0, 0, 0, 1 } };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, NULL);
	SDL_GPUViewport v = { vx, vy, vw, vh, 0.0f, 1.0f }; SDL_SetGPUViewport(rp, &v);
	/* Senran v36 guardrail: explicit full-destination scissor (the whole swapchain
	 * when presenting), never an inherited/stale one -- the viewport alone decides
	 * where the picture lands, the clear covers the pillars. dst 0: cover viewport. */
	{ SDL_Rect sc = { 0, 0, dst_w ? (int)dst_w : (int)(vx + vw + 0.5f), dst_h ? (int)dst_h : (int)(vy + vh + 0.5f) };
	  SDL_SetGPUScissor(rp, &sc); }
	SDL_BindGPUGraphicsPipeline(rp, p);
	SDL_GPUTextureSamplerBinding b = { .texture = src, .sampler = smp }; SDL_BindGPUFragmentSamplers(rp, 0, &b, 1);
	const int is_cas = p == p_cas || p == p_cas_cache || p == p_cas_quad;   /* v88 */
	/* v44: CAS k.x carries the weight scale -1/mix(8,5,sharp) precomputed here (0 when
	 * sharp <= 0.001, the identity the shader tested for), not sharp itself. */
	const float kx = is_cas ? (sharp > 0.001f ? -1.0f / (8.0f - 3.0f * (sharp < 1.0f ? sharp : 1.0f)) : 0.0f) : sharp;
	PostU u = { { rcp_x, rcp_y }, { org_x, org_y }, { kx, is_cas ? post_enh[0] : fast, post_enh[1], post_enh[2] } };   /* v42: CAS k.yzw = Smart Enhance */
	SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
	SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
	if (post_overlay_armed && (p == p_cas || p == p_cas_quad) && load != SDL_GPU_LOADOP_LOAD) {   /* Senran v72 CAS-direct; v86: CLEAR or full-cover DONT_CARE; v88: quad module too */
		n_post_overlay++;
		post_overlay_armed = 0; post_overlay_consumed = 1;
		if (post_overlay_cb) post_overlay_cb(cmd, rp);
	}
	SDL_EndGPURenderPass(rp);
}
static void pass(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, SDL_GPULoadOp load, SDL_GPUGraphicsPipeline *p, SDL_GPUTexture *src,
                 float vx, float vy, float vw, float vh, float sharp, float fast) {
	pass_uv(cmd, dst, load, p, src, vx, vy, vw, vh, sharp, fast, 1.0f / vw, 1.0f / vh, vx, vy,
	        (uint32_t)(vx + vw + 0.5f), (uint32_t)(vy + vh + 0.5f));   /* dst is exactly the viewport in pass()'s uses */
}
/* the framegen blend: prev and curr (both w x h) mixed by alpha (0.5 at 2x; 2/3 and 1/3 at 1.5x, v90) into dst */
static void pass_blend(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, SDL_GPUTexture *prev, SDL_GPUTexture *curr, uint32_t w, uint32_t h, float alpha) {
	SDL_GPUColorTargetInfo ct = { .texture = dst, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE, .clear_color = { 0, 0, 0, 1 } };
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, NULL);
	SDL_GPUViewport v = { 0, 0, (float)w, (float)h, 0.0f, 1.0f }; SDL_SetGPUViewport(rp, &v);
	SDL_BindGPUGraphicsPipeline(rp, p_blend);
	SDL_GPUTextureSamplerBinding b[2] = { { .texture = prev, .sampler = smp }, { .texture = curr, .sampler = smp } };
	SDL_BindGPUFragmentSamplers(rp, 0, b, 2);
	PostU u = { { 1.0f / (float)w, 1.0f / (float)h }, { 0, 0 }, { alpha, 0, 0, 0 } };   /* k.x = mix factor (blend_fs) */
	SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
	SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
	SDL_EndGPURenderPass(rp);
}

int post_fxaa_wanted(void) {   /* Senran v25: window.c asks before capturing a frame into its gtex slot */
	const char *e = getenv("RECOMP_POST_AA"); extern int gfx_gpu_fsr_active(void);
	int aa = e ? atoi(e) : gfx_gpu_fsr_active() ? 0 : settings_int("post_aa", 1);
	return aa < 0 ? 0 : aa > 2 ? 2 : aa;
}
/* Senran v25 present-copy+FXAA fusion: FXAA the scene frame straight into window.c's gtex slot
 * (the copy that slot used to receive), so present_tex skips its own FXAA pass into aa_tex.
 * One full-resolution pass fewer; FXAA algorithm/settings unchanged. 0: nothing recorded. */
int post_fxaa_into(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *src, SDL_GPUTexture *dst, uint32_t w, uint32_t h, uint32_t src_w, int aa) {
	if (!src || !dst || src == dst || !w || !h || !aa || !setup(gpu, SDL_GPU_TEXTUREFORMAT_INVALID)) return 0;
	if (src_w < w) src_w = w;
	/* Senran v38: src may be pitch-wide (display pitch 1024 vs width 960: at 2x a
	 * 2048-wide texture holding 1920 of picture). uv must span only w/src_w of
	 * the texture, not 0..1, or v25's fused FXAA squeezes the frame to 15/16
	 * of its present width (1787 of 1905.9 at 2400x1080, pillar R366). */
	pass_uv(cmd, dst, SDL_GPU_LOADOP_DONT_CARE, fxaa_pipe(), src, 0, 0, (float)w, (float)h,
	        0, aa == 2 ? 1.0f : 0.0f, 1.0f / (float)src_w, 1.0f / (float)h, 0, 0, w, h);
	n_post_fxaa++; n_post_fused++;
	return 1;
}

/* the frame src (sw x sh, `levels` mip levels: window.c gives a frame over twice the window's size a mip
 * chain to downsample through) presented into the swapchain's rect (dx, dy, dw, dh) from its source
 * rect (px, py, pw, ph). 1: done (cleared outside the rect, as the plain blit does); 0: nothing done --
 * post-processing off or unavailable, the caller blits. */
static int present_tex(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *src, uint32_t sw, uint32_t sh, uint32_t levels,
                 float px, float py, float pw, float ph, SDL_GPUTexture *swap, SDL_GPUTextureFormat swap_fmt, float dx, float dy, float dw, float dh, int already_fxaa,
                 uint32_t swap_w, uint32_t swap_h, uint64_t frame_key) {   /* Senran v36 swap dims; v42 frame_key: capture time of this frame (0: no represent cache) */
	const char *e = getenv("RECOMP_POST_AA"), *k = getenv("RECOMP_SHARPEN"), *h = getenv("RECOMP_HEADLESS");
	extern int gfx_gpu_fsr_active(void);
	int aa = e ? atoi(e) : gfx_gpu_fsr_active() ? 0 : settings_int("post_aa", 1);   /* 0 off, 1 FXAA, 2 fast FXAA (FSR anti-aliases the 3D frame itself: FXAA over it would only blur) */
	if (aa < 0) aa = 0;
	if (aa > 2) aa = 2;
	/* (Senran v12) read every present, so the menu's 0-5 slider applies live; a saved "sharpen" wins
	 * over the Setup env (RECOMP_SHARPEN=0 in a preset must not kill the slider), env is the first-run
	 * default, and a headless/scripted run keeps the env winning. */
	float sharp = (k && ((h && *h && *h != '0') || getenv("RECOMP_SHARPEN_FORCE"))) ? (float)atof(k) /* Senran v13 preset Maksimal: env sharpen memaksa */
	            : settings_has("sharpen") ? (float)settings_float("sharpen", 0.35)
	            : k ? (float)atof(k) : 0.35f;
	if (sharp < 0) sharp = 0; if (sharp > 1) sharp = 1;
	/* Senran v42 Smart Enhance (Display page): a screen filter fused into the CAS pass below --
	 * no extra pass, a few ALU per output pixel. Settings are percents; mode presets in overlay.cpp
	 * write the four sliders, Kustom is the user's own. Default off = identity, picture unchanged. */
	int enh = settings_int("smart_enhance", 0) != 0;
	/* Senran v81 lean present (Lowest default, individually toggleable):
	 * skip the full-screen CAS/Smart Enhance/sharpen pass; FXAA above is
	 * untouched, so with post_aa=2 the only post pass is fused FXAA Fast
	 * and present is the AA-only bilinear blit below. */
	const int lean = settings_int("lean_present", 0) != 0;
	const char *pfe = getenv("RECOMP_POST_FAST");
	const int post_fast = !lean && (pfe && *pfe ? *pfe != '0' : settings_int("post_fast", 0) != 0);   /* v84 */
	if (lean) { sharp = 0; enh = 0; }
	post_enh[0] = enh ? (float)settings_float("smart_bright", 0) / 100.0f : 0.0f;
	post_enh[1] = enh ? (float)settings_float("smart_sat", 100) / 100.0f : 1.0f;
	post_enh[2] = enh ? (float)settings_float("smart_contrast", 100) / 100.0f : 1.0f;
	if (enh) { sharp += ((float)settings_float("smart_sharp", 100) - 100.0f) / 200.0f; if (sharp < 0) sharp = 0; if (sharp > 1) sharp = 1; }
	if ((!aa && sharp <= 0 && !enh && !already_fxaa) || !src || dw < 1 || dh < 1 || !setup(gpu, swap_fmt)) {
		if ((++n_post_present % 300) == 0) fprintf(stderr, "    post v89: presents %u aa %d lean %d fxaa passes %u fused-capture %u cas passes %u cas-quad %u quad-fallback %u cache-hits %u enhance %d\n", n_post_present, aa, lean, n_post_fxaa, n_post_fused, n_post_cas, n_post_cas_quad, n_post_cas_quad_fallback, n_post_cache_hit, enh);
		return 0;
	}
	if ((++n_post_present % 300) == 0) fprintf(stderr, "    post v89: presents %u aa %d lean %d post-fast %d fxaa passes %u fetch %u fused-capture %u cas passes %u cas-dontcare %u cas-quad %u quad-fallback %u cache-hits %u overlay %u enhance %d sat %.0f%% sharp %.0f%% contrast %.0f%% bright %+.0f%%\n", n_post_present, aa, lean, post_fast, n_post_fxaa, n_post_fxaa_fetch, n_post_fused, n_post_cas, n_post_cas_dontcare, n_post_cas_quad, n_post_cas_quad_fallback, n_post_cache_hit, n_post_overlay, enh, post_enh[1] * 100, (double)settings_float("smart_sharp", 100), post_enh[2] * 100, post_enh[0] * 100);
	SDL_GPUTexture *cur = src;
	if (aa && !already_fxaa) {   /* FXAA at the frame's own resolution, into a copy with the same mip levels (rebuilt from it) */
		if (!ensure(gpu, &aa_tex, &aa_w, &aa_h, &aa_l, sw, sh, levels)) {   /* frame-sized: plain blit this present, render scale steps down if >2x */
			extern void gfx_gpu_render_scale_alloc_failed(const char *, uint32_t, uint32_t);
			gfx_gpu_render_scale_alloc_failed("post FXAA texture", sw, sh);
			return 0;
		}
		pass(cmd, aa_tex, SDL_GPU_LOADOP_DONT_CARE, fxaa_pipe(), src, 0, 0, (float)sw, (float)sh, 0, aa == 2 ? 1.0f : 0.0f); n_post_fxaa++;
		if (levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, aa_tex);
		cur = aa_tex;
	}
	uint32_t lv = 0;   /* the smallest level still at least the size it is drawn at (as window.c's own blit) */
	while (lv + 1 < levels && ph / (float)(2u << lv) >= dh && pw / (float)(2u << lv) >= dw) lv++;
	if (sharp <= 0 && !enh) {   /* AA only: the scaled blit straight into the swapchain */
		SDL_GPUBlitInfo bl = { .source = { .texture = cur, .mip_level = lv, .x = (Uint32)px >> lv, .y = (Uint32)py >> lv, .w = (Uint32)pw >> lv, .h = (Uint32)ph >> lv },
			.destination = { .texture = swap, .x = (Uint32)dx, .y = (Uint32)dy, .w = (Uint32)dw, .h = (Uint32)dh },
			.load_op = blit_load_op(dx, dy, dw, dh, swap_w, swap_h), .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_LINEAR };
		SDL_BlitGPUTexture(cmd, &bl);
		return 1;
	}
	/* Senran v84 post_fast (optional, default off): CAS/Smart Enhance at render
	 * resolution into out_tex, then one bilinear blit to the swapchain rect.
	 * At 2x on 2400x1080 that is 1920x1088 CAS taps instead of ~2400x1080
	 * output taps; the blit is a plain copy. Sharpening neighbours are render
	 * pixels and the upscale softens slightly -- labelled tradeoff, Maksimal
	 * and the default keep the v83 output-resolution CAS. Overlay fuse is not
	 * consumed here; window.c draws HUD/buttons after, as in v71. */
	if (post_fast && p_cas_cache && levels == 1 && px == 0 && py == 0 && pw == (float)sw && ph == (float)sh
	    && ensure(gpu, &out_tex, &out_w, &out_h, NULL, sw, sh, 1)) {
		n_post_cas++; pass_uv(cmd, out_tex, SDL_GPU_LOADOP_DONT_CARE, p_cas_cache, cur, 0, 0, (float)sw, (float)sh, sharp, 0,
		        1.0f / (float)sw, 1.0f / (float)sh, 0, 0, sw, sh);
		SDL_GPUBlitInfo bl = { .source = { .texture = out_tex, .w = sw, .h = sh },
			.destination = { .texture = swap, .x = (Uint32)dx, .y = (Uint32)dy, .w = (Uint32)dw, .h = (Uint32)dh },
			.load_op = blit_load_op(dx, dy, dw, dh, swap_w, swap_h), .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_LINEAR };
		SDL_BlitGPUTexture(cmd, &bl);
		return 1;
	}
	/* Senran/Mali (GoW vitart principle: present in one render pass, no extra full-window
	 * transfer on a tile GPU): when the whole frame is shown at level 0, CAS samples the
	 * frame directly at output-pixel centres -- the bilinear upscale the intermediate
	 * window-sized copy + blit used to do, without writing and re-reading ~2 MP. The
	 * uniform maps pos -> uv with one output pixel = rcp, so CAS's neighbour taps are
	 * output pixels exactly as before. RECOMP_POST_FUSE=0 restores the copy path. */
	{ const char *fe = getenv("RECOMP_POST_FUSE");
	  if ((!fe || atoi(fe) != 0) && levels == 1 && px == 0 && py == 0 && pw == (float)sw && ph == (float)sh) {
		/* Senran v42 represent cache: v41 presented 1.42x per new frame and re-ran the full
		 * CAS (+Smart Enhance) on the same picture each time -- window/post was ~8 ms/frame
		 * median, headroom the skill scenes needed, and the extra presents fed the flicker
		 * cadence. CAS once into a swapchain-sized cache keyed by the frame's capture time
		 * (+rect/sharp/enhance), re-presents blit it: identical pixels, overlay still drawn
		 * after on the swapchain. RECOMP_POST_CACHE=0 restores direct CAS. */
		const char *ce = getenv("RECOMP_POST_CACHE");
		if (frame_key && swap_w && swap_h && p_cas_cache && (!ce || atoi(ce) != 0)
		    && ensure(gpu, &cache_tex, &cache_w, &cache_h, NULL, swap_w, swap_h, 1)) {
			if (cache_key == frame_key && cache_rect[0] == dx && cache_rect[1] == dy && cache_rect[2] == dw && cache_rect[3] == dh
			    && cache_sharp == sharp && cache_enh[0] == post_enh[0] && cache_enh[1] == post_enh[1] && cache_enh[2] == post_enh[2]) n_post_cache_hit++;
			else {
				n_post_cas++; pass_uv(cmd, cache_tex, cas_load_op(dx, dy, dw, dh, swap_w, swap_h), p_cas_cache, cur, dx, dy, dw, dh, sharp, 0,
				        (pw / dw) / (float)sw, (ph / dh) / (float)sh, dx, dy, swap_w, swap_h);
				cache_key = frame_key; cache_rect[0] = dx; cache_rect[1] = dy; cache_rect[2] = dw; cache_rect[3] = dh;
				cache_sharp = sharp; cache_enh[0] = post_enh[0]; cache_enh[1] = post_enh[1]; cache_enh[2] = post_enh[2];
			}
			/* v44: blit only the picture rect (integer floor/ceil of the CAS viewport);
			 * the pillars are the blit's clear, exactly the black the cache held there.
			 * ~20% less blit at 2400x1080 (1906 of 2400 wide), identical pixels. */
			const Uint32 bx = dx > 0 ? (Uint32)dx : 0, by = dy > 0 ? (Uint32)dy : 0;
			Uint32 bw = (Uint32)(dx + dw + 0.999f) - bx, bh = (Uint32)(dy + dh + 0.999f) - by;
			if (bx + bw > swap_w) bw = swap_w - bx;
			if (by + bh > swap_h) bh = swap_h - by;
			SDL_GPUBlitInfo bl = { .source = { .texture = cache_tex, .x = bx, .y = by, .w = bw, .h = bh },
				.destination = { .texture = swap, .x = bx, .y = by, .w = bw, .h = bh },
				.load_op = SDL_GPU_LOADOP_CLEAR, .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_NEAREST };
			SDL_BlitGPUTexture(cmd, &bl);
			return 1;
		}
		/* Senran v88 quad tap-sharing, this direct-to-swapchain path only (the
		 * cache above and Post cepat keep the 9-tap module; the non-fused copy
		 * path below too, to limit scope): full-cover with even swapchain dims,
		 * so every 2x2 quad is four real pixels at even fragcoords and the
		 * neighbours' taps are exactly this pixel's. Anything else -- pillars,
		 * odd size, module unavailable -- is the counted fallback. */
		SDL_GPUGraphicsPipeline *cp = p_cas;
		if (dx == 0 && dy == 0 && swap_w && swap_h && dw == (float)swap_w && dh == (float)swap_h && !(swap_w & 1) && !(swap_h & 1)) {
			SDL_GPUGraphicsPipeline *qp = cas_quad_pipe(gpu, swap_fmt);
			if (qp) { cp = qp; n_post_cas_quad++; }
			else if (cas_quad_on()) n_post_cas_quad_fallback++;
		} else if (cas_quad_on()) n_post_cas_quad_fallback++;
		n_post_cas++; pass_uv(cmd, swap, cas_load_op(dx, dy, dw, dh, swap_w, swap_h), cp, cur, dx, dy, dw, dh, sharp, 0,
		        (pw / dw) / (float)sw, (ph / dh) / (float)sh, dx, dy, swap_w, swap_h);
		return 1;
	  } }
	/* sharpening at output resolution: scale into a window-sized copy, then CAS into the swapchain's rect */
	uint32_t ow = (uint32_t)(dw + 0.5f), oh = (uint32_t)(dh + 0.5f);
	if (!ensure(gpu, &out_tex, &out_w, &out_h, NULL, ow, oh, 1)) return 0;
	SDL_GPUBlitInfo bl = { .source = { .texture = cur, .mip_level = lv, .x = (Uint32)px >> lv, .y = (Uint32)py >> lv, .w = (Uint32)pw >> lv, .h = (Uint32)ph >> lv },
		.destination = { .texture = out_tex, .w = ow, .h = oh }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR };
	SDL_BlitGPUTexture(cmd, &bl);
	n_post_cas++; pass_uv(cmd, swap, cas_load_op(dx, dy, (float)ow, (float)oh, swap_w, swap_h), p_cas, out_tex, dx, dy, (float)ow, (float)oh, sharp, 0,
	        1.0f / (float)ow, 1.0f / (float)oh, dx, dy, swap_w ? swap_w : (uint32_t)(dx + (float)ow + 0.5f), swap_h ? swap_h : (uint32_t)(dy + (float)oh + 0.5f));   /* v86: pass() with the swap size known */
	return 1;
}

int post_present_ex(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *src, uint32_t sw, uint32_t sh, uint32_t levels,
                 float px, float py, float pw, float ph, SDL_GPUTexture *swap, SDL_GPUTextureFormat swap_fmt, float dx, float dy, float dw, float dh, int already_fxaa,
                 uint32_t swap_w, uint32_t swap_h, uint64_t frame_key) {
	return present_tex(gpu, cmd, src, sw, sh, levels, px, py, pw, ph, swap, swap_fmt, dx, dy, dw, dh, already_fxaa, swap_w, swap_h, frame_key);
}
int post_present(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *src, uint32_t sw, uint32_t sh, uint32_t levels,
                 float px, float py, float pw, float ph, SDL_GPUTexture *swap, SDL_GPUTextureFormat swap_fmt, float dx, float dy, float dw, float dh) {
	return present_tex(gpu, cmd, src, sw, sh, levels, px, py, pw, ph, swap, swap_fmt, dx, dy, dw, dh, 0, 0, 0, 0);
}

/* framegen's interpolated frame (window.c): prev and curr (both sw x sh, `levels` mip levels) mixed
 * 50/50 into a frame-sized copy, then that copy presented into the swapchain's rect exactly as
 * post_present presents a frame -- FXAA/CAS once, on the blend. With post-processing off the blend
 * is blitted plainly, so the interpolated frame still shows. 1: done; 0: nothing recorded (blend
 * unavailable, bad sizes) -- the caller presents curr normally and drops framegen for this frame. */
int post_present_blend_ex(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *prev, SDL_GPUTexture *curr, uint32_t sw, uint32_t sh, uint32_t levels,
                 float px, float py, float pw, float ph, SDL_GPUTexture *swap, SDL_GPUTextureFormat swap_fmt, float dx, float dy, float dw, float dh, int already_fxaa,
                 uint32_t swap_w, uint32_t swap_h, float alpha) {   /* v90 alpha: mix(prev,curr,alpha) */
	if (!prev || !curr || prev == curr || !sw || !sh || dw < 1 || dh < 1 || !setup(gpu, swap_fmt)) return 0;
	static int blend_tried;   /* created on framegen's first blend, so the framegen-off path is untouched */
	if (!blend_tried) {
		blend_tried = 1;
		fs_blend = shader(gpu, "blend_fs", SDL_GPU_SHADERSTAGE_FRAGMENT);
		if (fs_blend) p_blend = pipeline(gpu, fs_blend, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
		if (!p_blend) SDL_Log("post: framegen blend unavailable (%s): framegen presents plain frames", SDL_GetError());   /* not broken: FXAA/CAS carry on */
	}
	if (!p_blend) return 0;
	if (!ensure(gpu, &blend_tex, &blend_w, &blend_h, &blend_l, sw, sh, levels)) {   /* framegen blend copy at frame size: curr presents plainly, scale steps down if >2x */
		extern void gfx_gpu_render_scale_alloc_failed(const char *, uint32_t, uint32_t);
		gfx_gpu_render_scale_alloc_failed("framegen blend texture", sw, sh);
		return 0;
	}
	pass_blend(cmd, blend_tex, prev, curr, sw, sh, alpha); n_post_blend++;
	if (levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, blend_tex);
	if (present_tex(gpu, cmd, blend_tex, sw, sh, levels, px, py, pw, ph, swap, swap_fmt, dx, dy, dw, dh, already_fxaa, swap_w, swap_h, 0)) return 1;   /* blend: a new picture every present, no cache */
	uint32_t lv = 0;   /* post off: the plain scaled blit of the blend (window.c's own mip choice) */
	while (lv + 1 < levels && ph / (float)(2u << lv) >= dh && pw / (float)(2u << lv) >= dw) lv++;
	SDL_GPUBlitInfo bl = { .source = { .texture = blend_tex, .mip_level = lv, .x = (Uint32)px >> lv, .y = (Uint32)py >> lv, .w = (Uint32)pw >> lv, .h = (Uint32)ph >> lv },
		.destination = { .texture = swap, .x = (Uint32)dx, .y = (Uint32)dy, .w = (Uint32)dw, .h = (Uint32)dh },
		.load_op = blit_load_op(dx, dy, dw, dh, swap_w, swap_h), .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_LINEAR };
	SDL_BlitGPUTexture(cmd, &bl);
	return 1;
}

int post_present_blend(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *prev, SDL_GPUTexture *curr, uint32_t sw, uint32_t sh, uint32_t levels,
                 float px, float py, float pw, float ph, SDL_GPUTexture *swap, SDL_GPUTextureFormat swap_fmt, float dx, float dy, float dw, float dh) {
	return post_present_blend_ex(gpu, cmd, prev, curr, sw, sh, levels, px, py, pw, ph, swap, swap_fmt, dx, dy, dw, dh, 0, 0, 0, 0.5f);
}
