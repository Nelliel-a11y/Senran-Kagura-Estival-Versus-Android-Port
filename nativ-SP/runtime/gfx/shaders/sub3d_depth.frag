#version 450
layout(set = 2, binding = 0) uniform sampler2D z;   // the sub-1x layer's depth texture: its depth in .r
layout(set = 3, binding = 0) uniform U { vec2 f; } u;   // scene texel -> layer texel factor (0.75 / 0.5)
// Senran v116 sub3d_msl's main0_sub3d_depth: the layer's depth written back
// into the scene depth (nearest layer texel), so depth views, readbacks and
// later scenes see the depth the 3D pass left, at scene resolution.
void main() { gl_FragDepth = texelFetch(z, ivec2(gl_FragCoord.xy * u.f), 0).r; }
