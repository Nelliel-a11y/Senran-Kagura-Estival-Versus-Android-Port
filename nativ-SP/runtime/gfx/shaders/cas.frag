#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// post.c's cas_fs (AMD FidelityFX CAS, the published algorithm): the same steps, colour maths mediump (v15, post_common.glsl)
void main() {
	highp vec2 r = u.rcp, uv = (gl_FragCoord.xy - u.origin) * r;
	vec3 a = tap(uv + vec2(-r.x, -r.y)), b = tap(uv + vec2(0.0, -r.y)), c = tap(uv + vec2(r.x, -r.y));
	vec3 d = tap(uv + vec2(-r.x, 0.0)), e = tap(uv), f = tap(uv + vec2(r.x, 0.0));
	vec3 g = tap(uv + vec2(-r.x, r.y)), h = tap(uv + vec2(0.0, r.y)), i = tap(uv + vec2(r.x, r.y));
	mediump vec4 k = u.k;   /* v89: PostU is declared before precision mediump, so u.k was highp and sqrt/w/enhance ran FP32 on Mali */
	vec3 col = e;
	if (k.x != 0.0) {   /* v44: k.x is the precomputed weight scale -1/mix(8,5,sharp) (0 = sharp 0, identity); no per-pixel scalar division. v89: mn/mx/amp only paid when sharpening */
		vec3 mn = min(min(min(d, e), min(f, b)), h), mx = max(max(max(d, e), max(f, b)), h);
		mn += min(mn, min(min(a, c), min(g, i))); mx += max(mx, max(max(a, c), max(g, i)));
		vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) * (1.0 / max(mx, vec3(1e-5))), 0.0, 1.0));
		vec3 w = amp * k.x;
		col = (b * w + d * w + f * w + h * w + e) * (1.0 / (1.0 + 4.0 * w));
	}
	/* Senran v42 Smart Enhance, fused into this CAS pass (no extra pass): k.y brightness
	 * (-0.5..0.5), k.z saturation x, k.w contrast x; 0/1/1 = identity (enhance off, v89 skipped). */
	if (k.y != 0.0 || k.z != 1.0 || k.w != 1.0) {
		col = (col - 0.5) * k.w + 0.5 + k.y;
		col = mix(vec3(lum(col)), col, k.z);
	}
	o = vec4(clamp(col, 0.0, 1.0), 1.0);
}
