#version 460
layout(binding=0) uniform sampler2D wetImage;
layout(binding=1) uniform sampler2D fullDepth;
layout(binding=2) uniform sampler2D edgeMask;
layout(location=0) out vec4 outColor;
void main(){
    vec2 uv=gl_FragCoord.xy/vec2(textureSize(fullDepth,0));
    vec4 wet=textureLod(wetImage,uv,0.);
    if(textureLod(edgeMask,uv,0.).r>0.0){
        vec2 grid=gl_FragCoord.xy*.5-.5, frac=fract(grid);
        ivec2 lower=ivec2(floor(grid)), best=lower;
        float z=texelFetch(fullDepth,ivec2(gl_FragCoord.xy),0).r;
        float mind=1.e20,bw=-1.;
        float lo=1.,hi=0.;
        for(int y=0;y<2;y++)for(int x=0;x<2;x++){
            ivec2 loc=clamp(lower+ivec2(x,y),ivec2(0),textureSize(wetImage,0)-1);
            float tap=texelFetch(fullDepth,loc*2+1,0).r;
            lo=min(lo,tap);hi=max(hi,tap);
            float err=abs(z-tap);
            float weight=(x==0?1.-frac.x:frac.x)*(y==0?1.-frac.y:frac.y);
            if(err<mind||(err==mind&&weight>bw)){best=loc;mind=err;bw=weight;}
        }
        // A filtered mask can also see an adjacent footprint. Keep the
        // bilinear result unless these four taps span a depth step.
        if(hi-lo>max(1.e-6,(1.-hi)*.035))wet=texelFetch(wetImage,best,0);
    }
    outColor=wet;
}
