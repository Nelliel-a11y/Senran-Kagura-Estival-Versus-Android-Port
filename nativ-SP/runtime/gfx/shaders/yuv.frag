#version 450
// Senran v13 aux pass (gfx_gpu.c aux_pass; MSL twin aux_msl there): one fragment shader, two modes,
// both "two/three textures in, one colour out" over a full-screen triangle.
// mode 0: YUV420P2/P3 -> RGBA8, gfx_soft.c's BT.601 arithmetic exactly (its yuv fast path):
//   s0 = Y plane (R8, w x h), s1 = interleaved chroma (R8G8, ceil(w/2) x ceil(h/2)) for P2 or the
//   first chroma plane (R8) for P3, s2 = P3's second chroma plane (R8; a dummy for P2).
//   p.y: full range (swizzle >= 2); p.z: first chroma byte is U (swizzle odd), else V first;
//   p.w: planar (P3). Chroma is point-sampled at (x/2, y/2), as the CPU decode reads it.
// mode 1: the mixed-resolution delta composite: s0 = the 1x layer after the group drew into it,
//   s1 = the 1x seed it started from; out = s0 - s1, blended ONE/ONE onto the scaled scene.
//   q.xy = 1 / scene size in texels, so gl_FragCoord maps to the layers' UV (linear: the delta
//   upsamples bilinearly). s2 is a dummy.
layout(set = 2, binding = 0) uniform sampler2D s0;
layout(set = 2, binding = 1) uniform sampler2D s1;
layout(set = 2, binding = 2) uniform sampler2D s2;
layout(set = 3, binding = 0, std140) uniform AuxU { uvec4 p; vec4 q; } u;
layout(location = 0) out vec4 o;
void main() {
	if (u.p.x == 1u) {
		vec2 uv = gl_FragCoord.xy * u.q.xy;
		o = texture(s0, uv) - texture(s1, uv);
		return;
	}
	ivec2 P = ivec2(gl_FragCoord.xy);
	float yy = floor(texelFetch(s0, P, 0).r * 255.0 + 0.5);
	float a, b;
	if (u.p.w != 0u) {
		a = floor(texelFetch(s1, P / 2, 0).r * 255.0 + 0.5);
		b = floor(texelFetch(s2, P / 2, 0).r * 255.0 + 0.5);
	} else {
		vec2 c = texelFetch(s1, P / 2, 0).rg;
		a = floor(c.r * 255.0 + 0.5);
		b = floor(c.g * 255.0 + 0.5);
	}
	float uu = u.p.z != 0u ? a : b;
	float vv = u.p.z != 0u ? b : a;
	float Y = u.p.y != 0u ? yy / 255.0 : (yy - 16.0) * (1.0 / 219.0);
	float U = u.p.y != 0u ? (uu - 128.0) / 255.0 : (uu - 128.0) * (1.0 / 224.0);
	float V = u.p.y != 0u ? (vv - 128.0) / 255.0 : (vv - 128.0) * (1.0 / 224.0);
	o = vec4(clamp(vec3(Y + 1.402 * V, Y - 0.344136 * U - 0.714136 * V, Y + 1.772 * U), 0.0, 1.0), 1.0);
}
