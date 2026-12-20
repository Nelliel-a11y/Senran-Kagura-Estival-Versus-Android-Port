// post.c's PostU (k.x: CAS sharpness) and helpers; fragment sampler set 2, uniform buffer set 3
layout(set = 2, binding = 0) uniform sampler2D t;
layout(set = 3, binding = 0, std140) uniform PostU { vec2 rcp; vec2 origin; vec4 k; } u;
layout(location = 0) out vec4 o;
/* Senran v15: colour/luma maths at mediump (RelaxedPrecision -> FP16 on Mali-G57, whose
 * FP16 rate is double FP32). The source is an 8-bit frame, so FP16's ~11-bit mantissa
 * keeps every input value and the algorithms in cas.frag/fxaa.frag unchanged; only
 * UV/position maths is declared highp there, where FP16 would visibly step.
 * Window/post measured 7.5 ms of the 26.6 ms GPU busy in v14's 1.5x skill drops --
 * the second-largest bucket. (Declared after the uniform/out above so those stay highp.) */
precision mediump float;
float lum(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
vec3 tap(highp vec2 uv) { return textureLod(t, uv, 0.0).rgb; }
