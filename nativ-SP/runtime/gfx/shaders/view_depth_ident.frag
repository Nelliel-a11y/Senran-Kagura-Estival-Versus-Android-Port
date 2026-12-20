#version 450
// Senran v89: identity F32 depth view (shadowMap). gfx_gpu.c only selects this
// when srcpix() is provably the identity (mode 2 RRR1, offset 0, tex/tgt
// stride and bpp equal, no MSAA, integer render scale, same guest dims), so
// the general view_depth.frag would fetch exactly this texel after its
// per-fragment integer div/mod addressing. Same output, no addressing maths.
// Vulkan only; Metal keeps main0_view_depth (gfx_gpu.c never picks this there).
layout(set = 2, binding = 0) uniform sampler2D src;
layout(location = 0) out vec4 o;
void main() { o = vec4(texelFetch(src, ivec2(gl_FragCoord.xy), 0).r, 0.0, 0.0, 1.0); }
