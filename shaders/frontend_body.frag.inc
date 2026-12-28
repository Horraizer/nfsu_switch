void main() {
    vec2 uv=inTexcoord;
    if (frame.options.x!=0u) uv.y=1.0-uv.y;
    vec4 texel=floor(texture(baseTexture,uv)*255.0+0.5);
    // Original ps_1_1 COLOR0/COLOR1 are saturated inputs. Diffuse and
    // alpha in this backend carry the final factor2 from car.efx already.
    vec4 diffuse=clamp(vec4(inDiffuse,inAlphaScale)*.5,0.0,1.0);
    vec4 specular=clamp(vec4(inAdditive,inEnvironmentPower),0.0,1.0);
    vec3 environment=vec3(0);
    if (material.surface_gates.z!=0.0)
        environment=4.0*material.surface_gates.z*cubeSample(inCubeDirection)*
            (material.surface_environment_min.rgb+specular.a*material.surface_environment_range.rgb);
    vec3 value=clamp(floor(texel.rgb*(2.0*diffuse.rgb)+texel.a*(2.0*diffuse.a)*(specular.rgb+environment)+0.5),0.0,255.0);
    if (material.alpha.w>0.5) {
        uint lamp_mode=uint(material.alpha.w+0.5);
        vec3 lamp=lamp_mode==1u ? vec3(120,120,110) : lamp_mode==2u ? vec3(52,4,2) :
            lamp_mode==3u ? vec3(192,28,18) : vec3(0);
        value+=floor((vec3(255)-value)*lamp*(1.0/255.0)+0.5);
    }
    float alpha=clamp(floor(texel.a*(2.0*diffuse.a)+0.5),0.0,255.0);
    outColor=vec4(value/255.0,alpha/255.0);
}
