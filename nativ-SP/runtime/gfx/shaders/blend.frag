#version 450
// post.c's blend_fs (Senran v13 framegen): 50/50 mix of the previous and current
// frame (k.x = mix factor), fragment samplers set 2 bindings 0/1, uniform set 3.
layout(set = 2, binding = 0) uniform sampler2D t0;
layout(set = 2, binding = 1) uniform sampler2D t1;
layout(set = 3, binding = 0, std140) uniform PostU { vec2 rcp; vec2 origin; vec4 k; } u;
layout(location = 0) out vec4 o;
precision mediump float;   /* Senran v15: colour mix at FP16 on Mali, UV highp (post_common.glsl) */
void main() {
	highp vec2 uv = (gl_FragCoord.xy - u.origin) * u.rcp;
	o = vec4(mix(textureLod(t0, uv, 0.0).rgb, textureLod(t1, uv, 0.0).rgb, u.k.x), 1.0);
}
