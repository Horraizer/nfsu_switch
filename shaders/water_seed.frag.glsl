#version 460
layout(binding=1) uniform sampler2D depth;
layout(location=1) out float edge;
void main(){
    ivec2 p=ivec2(gl_FragCoord.xy)*2;
    float d=texelFetch(depth,p+ivec2(1,1),0).r;
    float jump=max(abs(d-texelFetch(depth,p,0).r),
                   max(abs(d-texelFetch(depth,p+ivec2(1,0),0).r),abs(d-texelFetch(depth,p+ivec2(0,1),0).r)));
    // A silhouette on a cell boundary has zero jump in both cells.
    // Mark the upper-left tap of each discontinuous bilinear footprint.
    // The filtered mask reaches all four pixels sharing that footprint.
    ivec2 last=textureSize(depth,0)-1;
    vec4 z=vec4(d,texelFetch(depth,min(p+ivec2(3,1),last),0).r,
                  texelFetch(depth,min(p+ivec2(1,3),last),0).r,
                  texelFetch(depth,min(p+ivec2(3,3),last),0).r);
    float lo=min(min(z.x,z.y),min(z.z,z.w));
    float hi=max(max(z.x,z.y),max(z.z,z.w));
    edge=float(max(jump,hi-lo)>max(1.e-6,(1.-hi)*.035));
    gl_FragDepth=d;
}
