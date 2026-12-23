#version 450
// Senran vc217 candidate: mob 0.5x delta composite (gfx_gpu.c
// mob_half_group; MSL twin there). s0 = half layer after the mob draws,
// s1 = its seed (scene downscaled), s2 = half layer depth. Out =
// s0 - s1, blended ONE/ONE onto the scene; gl_FragDepth = the mob
// depth, and the pipeline's strict depth test/write decides occlusion
// against wall/main/boss/playable texels already in the scene.
// q.xy = 1 / scene size in texels, q.z = depth clear value (empty
// layer texels discard before any blend/write).
layout(set = 2, binding = 0) uniform sampler2D s0;
layout(set = 2, binding = 1) uniform sampler2D s1;
layout(set = 2, binding = 2) uniform sampler2D s2;
layout(set = 3, binding = 0, std140) uniform U { vec4 q; } u;
layout(location = 0) out vec4 o;
void main() {
	vec2 uv = gl_FragCoord.xy * u.q.xy;
	float z = texture(s2, uv).r;
	if (z == u.q.z) discard;
	o = texture(s0, uv) - texture(s1, uv);
	gl_FragDepth = z;
}
