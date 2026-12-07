#version 460
layout(binding=0) uniform sampler2D scene;
layout(binding=1) uniform sampler2D depth;
layout(location=0) out vec4 wet;
layout(location=1) out vec4 background;
void main(){
    ivec2 p=ivec2(gl_FragCoord.xy)*2;
    float d=texelFetch(depth,p+ivec2(1,1),0).r;
    vec3 b=texelFetch(scene,p+ivec2(1,1),0).rgb;
    float jump=max(abs(d-texelFetch(depth,p,0).r),
                   max(abs(d-texelFetch(depth,p+ivec2(1,0),0).r),abs(d-texelFetch(depth,p+ivec2(0,1),0).r)));
    wet=vec4(b,0.);
    background=vec4(b,float(jump>max(1.e-6,(1.-d)*.035)));
    gl_FragDepth=d;
}
