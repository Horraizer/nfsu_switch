void main(){
    vec2 uv=inTexcoord;
    if(frame.options.x!=0u)uv.y=1.0-uv.y;
    vec4 sampled=texture(baseTexture,uv);
    float a=floor(sampled.a*255.0+0.5);
    outColor=vec4(sampled.rgb*inColor.bgr*2.0,floor(clamp(a*material.alpha.x+0.5,0.0,255.0))/255.0);
    outColor.rgb+=sampled.rgb*projectedHeadlight()*2.0;
}
