#version 460
layout(binding=1) uniform sampler2D sceneDepth;
void main() {
    // Sample the opaque scene at the center of each compact smoke pixel.
    ivec2 nativePixel=ivec2(gl_FragCoord.xy)*ivec2(2,3)+ivec2(1);
    gl_FragDepth=texelFetch(sceneDepth,nativePixel,0).r;
}
