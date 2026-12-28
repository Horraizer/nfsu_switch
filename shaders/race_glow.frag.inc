void main() {
    vec2 uv=inTexcoord;
    if(frame.options.x!=0u)uv.y=1.0-uv.y;
    vec4 sampled=texture(baseTexture,uv);
    outColor=vec4(sampled.rgb*(material.environment_color.rgb/255.0)*2.0,sampled.a*material.alpha.x*2.0);
}
