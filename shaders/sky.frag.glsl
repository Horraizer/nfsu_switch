#version 460

// Recovered world.efx modulation: texture * vertex RGBA * 2.
// Byte rounding and nearest sampling follow the CPU reference approximation.
// The manifest selects each texture's alpha-test and blend state.

// The sky writes no depth, so testing depth before shading changes no
// pixel; it keeps the diagnostic discard below from forcing late depth
// tests, so the opaque world rejects every covered sky fragment (issue 227).
layout (early_fragment_tests) in;

layout (location = 1) in vec4 inColor;
layout (location = 2) in vec2 inTexcoord;

layout (location = 0) out vec4 outColor;

layout (std140, binding = 0) uniform Frame {
    vec4 eye;
    vec4 right;
    vec4 up;
    vec4 forward;
    vec4 projection;
    vec4 light;
    uvec4 options;
} frame;

// Per draw. fallback.frag.glsl declares the same block, so one layout is
// bound for both programs.
layout (std140, binding = 2) uniform Material {
    // rgb: the fallback_color bytes (0..255); a: 1 when the checker is on.
    vec4 fallback;
    // x: alpha_min, y: alpha_range, z: diffuse gate, w: lamp mode 0..3.
    vec4 alpha;
    // rgb: EnvmapMin and EnvmapRange.
    vec4 environment_min;
    vec4 environment_range;
    // rgb: the constant environment colour bytes (0..255); a: EnvmapPower.
    vec4 environment_color;
} material;

layout (binding = 0) uniform sampler2D baseTexture;

void main() {
    vec2 uv = inTexcoord;
    if (frame.options.x != 0u) uv.y = 1.0 - uv.y;
    // Keep both inputs rounded to bytes. A product divided by 255
    // is at least 1/510 from a half-integer, well beyond float error
    // even at 2*255. Avoid integer division in every sky layer/face.
    vec4 texel = floor(texture(baseTexture, uv) * 255.0 + 0.5);
    // Test the raw texel before the doubled source alpha.
    if (texel.a < float(frame.options.w)) discard;
    vec4 vertex = clamp(floor(inColor * 255.0 + 0.5), 0.0, 255.0);
    vec4 value = min(vec4(255.0), floor(texel * vertex * (2.0 / 255.0) + 0.5));
    outColor = value / 255.0;
}
