#version 460
layout(binding=0) uniform sampler2D historyTexture;
layout(location=0) out vec4 outColor;
void main() {
    // History and scene have identical extents before AA/upscaling.
    // Fragment coordinates include the viewport offset in split-screen.
    outColor=vec4(texelFetch(historyTexture,ivec2(gl_FragCoord.xy),0).rgb,0.0);
}
