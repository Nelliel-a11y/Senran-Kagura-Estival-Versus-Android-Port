#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_KHR_shader_subgroup_quad : require
#include "post_common.glsl"
// Senran v88: cas.frag with quad tap-sharing (post.c RECOMP_CAS_QUAD, default off since v89;
// =0 the 9-tap module). Same CAS + Smart Enhance maths, same tap positions; each
// pixel fetches 4 of its 9 taps and takes the other 5 from its 2x2 quad neighbours
// by subgroup quad swap. A neighbour's tap position is exactly one of mine (uv =
// (fragcoord - origin) * r, so fragcoord + 1 is uv + r.x), so the shared values
// are the identical bilinear samples the 9-tap shader fetched -- output identical
// up to uv rounding in the last ulp. post.c only selects this pipeline for a
// full-cover destination with even width and height, so every quad is four real
// pixels aligned to even fragcoords; pillar/cache/Post cepat keep cas.frag.
// No MSL twin: Metal keeps cas_fs (post.c never creates this pipeline there).
//
// Lane (qx, qy) = fragcoord parity, sx/sy = the outward signs. Each lane fetches
// the 2x2 block in its outward quadrant: v0 outer corner, v1 vertical-outward
// edge, v2 horizontal-outward edge, v3 centre. The quad's 16 fetched positions
// are exactly the 4x4 grid the four 3x3 neighbourhoods cover, disjoint. Five
// quad swaps then give every lane its missing taps: the centre swaps supply the
// cross neighbours and the far corner, H(v1)/V(v2) the remaining corners. All
// swaps run unconditionally (uniform control flow); the per-lane choice between
// already-swapped values is a select. Verified by simulation over all 4 lanes:
// reconstructed a..i identical to the 9 fetched taps.
void main() {
	highp vec2 r = u.rcp, uv = (gl_FragCoord.xy - u.origin) * r;
	bool qx = (int(gl_FragCoord.x) & 1) != 0, qy = (int(gl_FragCoord.y) & 1) != 0;
	highp vec2 s = vec2(qx ? r.x : -r.x, qy ? r.y : -r.y);   /* outward step */
	vec3 v0 = tap(uv + s), v1 = tap(uv + vec2(0.0, s.y)), v2 = tap(uv + vec2(s.x, 0.0)), v3 = tap(uv);
	vec3 hv1 = subgroupQuadSwapHorizontal(v1), vv2 = subgroupQuadSwapVertical(v2);
	vec3 hv3 = subgroupQuadSwapHorizontal(v3), vv3 = subgroupQuadSwapVertical(v3), dv3 = subgroupQuadSwapDiagonal(v3);
	/* v89 branchless: CAS needs only the cross set {b,d,f,h}={v1,vv3,v2,hv3},
	 * the corner set {a,c,g,i}={v0,hv1,vv2,dv3} and e=v3 -- min/max/sum over
	 * the sets, no per-lane reconstruction. v88's 8 ternaries became divergent
	 * control flow on Mali-G57 and window regressed ~+1.0 ms vs v87 on device,
	 * so quad is default-off in v89 launch; this form is for a future A/B. */
	mediump vec4 k = u.k;   /* v89: u.k was highp (declared before precision mediump) */
	vec3 col = v3;
	if (k.x != 0.0) {
		vec3 cross = v1 + vv3 + v2 + hv3;
		vec3 mn = min(min(min(v1, vv3), min(v2, hv3)), v3), mx = max(max(max(v1, vv3), max(v2, hv3)), v3);
		mn += min(mn, min(min(v0, hv1), min(vv2, dv3))); mx += max(mx, max(max(v0, hv1), max(vv2, dv3)));
		vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) * (1.0 / max(mx, vec3(1e-5))), 0.0, 1.0));
		vec3 w = amp * k.x;
		col = (cross * w + v3) * (1.0 / (1.0 + 4.0 * w));
	}
	if (k.y != 0.0 || k.z != 1.0 || k.w != 1.0) {
		col = (col - 0.5) * k.w + 0.5 + k.y;
		col = mix(vec3(lum(col)), col, k.z);
	}
	o = vec4(clamp(col, 0.0, 1.0), 1.0);
}
