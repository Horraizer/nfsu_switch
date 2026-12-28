#version 460
// Main-view FE lights and unprojected shadow. UVs are already final.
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
    vec4 environment_range;
    vec4 environment_color;
} material;
layout (binding = 0) uniform sampler2D baseTexture;
layout (binding = 1) uniform sampler2D reflectionTexture;

void main() {
    vec4 sampled = texture(baseTexture, inTexcoord);
    if (material.alpha.w == 8.0) {
        outColor = vec4(sampled.rgb*(material.environment_color.rgb/255.0)*2.0,
                        sampled.a*material.alpha.x*2.0);
        return;
    }
    vec4 texel = floor(sampled * 255.0 + 0.5);
    vec3 vertex = clamp(floor(inColor.rgb * 255.0 + 0.5), 0.0, 255.0);
    vec3 color = floor(texel.rgb * vertex * (1.0/255.0) + 0.5);
    float alpha = clamp(floor(texel.a * material.alpha.x + 0.5), 0.0, 255.0);
    outColor = vec4(color / 255.0, alpha / 255.0);
}
