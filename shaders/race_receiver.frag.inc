void main(){
    vec2 uv=inTexcoord;
    if(frame.options.x!=0u)uv.y=1.0-uv.y;

    vec4 dc=texture(baseTexture,uv);
    vec3 reflected=vec3(0.0);
    if((frame.options.z & 2u)!=0u) {
        vec3 delta=inWorld-frame.eye.xyz;
        vec2 screen_uv=vec2(0.5)+vec2(dot(frame.right.xyz,delta)*frame.projection.x,
            -dot(frame.up.xyz,delta)*frame.projection.y)*(0.5/dot(frame.forward.xyz,delta));
        reflected=texture(reflectionTexture,screen_uv).rgb;
    }
    outColor=vec4(dc.rgb*(inColor.bgr+projectedHeadlight())*2.0+inColor.a*dc.a*reflected,1.0);
}
