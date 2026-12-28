#version 460
// Main FE room only. The caller checks for the neutral legacy material,
// vertex modulation, unanimated UVs, no alpha cutoff and no headlamps.
layout (location = 0) in vec3 inWorld;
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
layout (std140, binding = 2) uniform Material {
    vec4 fallback;
    vec4 alpha;
    vec4 environment_min;
} material;
layout (binding = 0) uniform sampler2D baseTexture;
layout (binding = 1) uniform sampler2D reflectionTexture;

void main() {
    vec4 sampled = texture(baseTexture, inTexcoord);
    if (material.environment_min.w > 0.5) {
        vec3 delta = inWorld - frame.eye.xyz;
        vec2 reflected_uv = vec2(0.5) + vec2(dot(frame.right.xyz,delta)*frame.projection.x,
            -dot(frame.up.xyz,delta)*frame.projection.y)*(0.5/dot(frame.forward.xyz,delta));
        vec3 reflection = texture(reflectionTexture, reflected_uv).rgb;
        outColor = vec4(sampled.rgb*inColor.rgb*2.0+inColor.a*sampled.a*reflection,1.0);
        return;
    }
    // For byte inputs the nearest half-step is at least 1/510 away.
    vec4 texel = floor(sampled * 255.0 + 0.5);
    vec3 vertex = clamp(floor(inColor.rgb * 255.0 + 0.5), 0.0, 255.0);
    vec3 color = floor(texel.rgb * vertex * (1.0 / 255.0) + 0.5);
    outColor = vec4(color / 255.0, texel.a / 255.0);
}
