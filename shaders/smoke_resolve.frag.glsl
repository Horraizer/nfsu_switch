#version 460
layout(binding=0) uniform sampler2D smokeLayer;
layout(binding=1) uniform sampler2D sceneDepth;
layout(binding=2) uniform sampler2D lowDepth;
layout(location=0) out vec4 outColor;
void main() {
    const vec2 scale=vec2(2.,3.);
    const ivec2 last=ivec2(960,360)-1;
    vec2 point=gl_FragCoord.xy/scale;
    vec2 uv=clamp(point,vec2(.5),vec2(last)+.5)/vec2(textureSize(smokeLayer,0));
    vec4 smoke=textureLod(smokeLayer,uv,0.);
    ivec2 lower=ivec2(floor(point-.5));
    // Center the gather between texels so its four taps match the candidates,
    // even on a native row aligned exactly with a compact texel center.
    vec2 gatherUV=vec2(clamp(lower,ivec2(0),last-1)+1)/vec2(textureSize(smokeLayer,0));
    if(smoke.a==0.) {
        // A depth-matching neighbor can carry smoke with zero bilinear weight.
        // At a border these four active texels include all clamped candidates.
        vec4 alpha=textureGather(smokeLayer,gatherUV,3);
        if(all(equal(alpha,vec4(0.))))discard;
    }
    // Match the nearby low-resolution surfaces to this full-resolution pixel.
    float z=texelFetch(sceneDepth,ivec2(gl_FragCoord.xy),0).r;
    float threshold=max(1.e-6,(1.-z)*.035);
    vec4 z4=textureGather(lowDepth,gatherUV,0);
    // Only the active rectangle contains current smoke and depth. Clamp every
    // neighbor separately on its border so padding cannot affect the resolve.
    if(any(lessThan(lower,ivec2(0))) || any(greaterThanEqual(lower,last))){
        z4=vec4(texelFetch(lowDepth,clamp(lower+ivec2(0,1),ivec2(0),last),0).r,
                texelFetch(lowDepth,clamp(lower+ivec2(1,1),ivec2(0),last),0).r,
                texelFetch(lowDepth,clamp(lower+ivec2(1,0),ivec2(0),last),0).r,
                texelFetch(lowDepth,clamp(lower,ivec2(0),last),0).r);
    }
    if(any(greaterThan(abs(z4-vec4(z)),vec4(threshold)))){
        vec4 err=abs(z4-vec4(z));
        vec2 grid=point-.5,f=fract(grid);
        ivec2 lo=ivec2(floor(grid)),hi=last;
        vec4 w=vec4((1.-f.x)*f.y,f.x*f.y,f.x*(1.-f.y),(1.-f.x)*(1.-f.y));
        float nearest=min(min(err.x,err.y),min(err.z,err.w));
        vec4 score=mix(vec4(-1.),w,equal(err,vec4(nearest)));
        float best=max(max(score.x,score.y),max(score.z,score.w));
        // Gather order is upper-left, upper-right, lower-right, lower-left.
        // Break equal-depth ties by bilinear weight, then row-major order.
        ivec2 delta=best==score.w ? ivec2(0,0) :
                    best==score.z ? ivec2(1,0) :
                    best==score.x ? ivec2(0,1) : ivec2(1,1);
        smoke=texelFetch(smokeLayer,clamp(lo+delta,ivec2(0),hi),0);
    }
    if(smoke.a==0.)discard;
    outColor=smoke;
}
