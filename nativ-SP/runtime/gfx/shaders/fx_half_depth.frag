#version 450
// Senran vc217 candidate: particle 0.5x layer depth (gfx_gpu.c
// fx_half_group; MSL twin there). Conservative 2x2 downsample of the
// scene depth: the closest occluder wins, so particles behind a
// main/boss/wall edge stay hidden instead of leaking through.
// q.xy = scene size in texels, q.z = depth direction (-1 smaller is
// closer, +1 larger is closer).
layout(set = 2, binding = 0) uniform sampler2D z;
layout(set = 3, binding = 0, std140) uniform U { vec4 q; } u;
void main() {
	ivec2 p = ivec2(gl_FragCoord.xy) * 2;
	ivec2 hi = ivec2(u.q.xy) - 1;
	float a = texelFetch(z, min(p, hi), 0).r;
	float b = texelFetch(z, min(p + ivec2(1, 0), hi), 0).r;
	float c = texelFetch(z, min(p + ivec2(0, 1), hi), 0).r;
	float d = texelFetch(z, min(p + ivec2(1, 1), hi), 0).r;
	gl_FragDepth = u.q.z < 0.0 ? min(min(a, b), min(c, d))
	                           : max(max(a, b), max(c, d));
}
