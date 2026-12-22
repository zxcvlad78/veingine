#version 330 core
in vec3 tint;
in vec3 surface_normal;
in vec3 world_position;
in vec4 light_position;
uniform int lit;
uniform int shadow_pass;
uniform sampler2D shadow_map;
uniform vec3 eye;
out vec4 fragment;
float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float noise(vec2 p){
    vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+vec2(1)),f.x),f.y);
}
float visibility(vec3 n,vec3 sun){
    vec3 uv=light_position.xyz/light_position.w*0.5+0.5;
    if(any(lessThan(uv,vec3(0)))||any(greaterThan(uv,vec3(1))))return 1.0;
    float bias=max(0.00055,0.0016*(1.0-max(dot(n,sun),0.0)));
    vec2 texel=1.0/vec2(textureSize(shadow_map,0));
    float result=0.0;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
        float depth=texture(shadow_map,uv.xy+vec2(x,y)*texel).r;
        result+=uv.z-bias<=depth?1.0:0.0;
    }
    return result/9.0;
}
void main() {
    if(shadow_pass!=0){fragment=vec4(0);return;}
    if(lit==0){fragment=vec4(tint,1.0);return;}
    vec3 n=normalize(surface_normal);
    vec3 sun=normalize(vec3(-0.65,0.9,0.45));
    float diffuse=max(dot(n,sun),0.0);
    float ambient=0.38+0.16*max(n.y,0.0);
    vec3 warm=vec3(1.0,0.89,0.75);
    vec3 cool=vec3(0.70,0.83,1.0);
    vec3 color=tint;
    if(lit==2){
        float grain=noise(world_position.xz*25.0);
        float patch=noise(world_position.xz*1.6);
        color*=0.82+0.16*grain+0.18*patch;
        color=mix(color,vec3(.27,.23,.17),0.42*smoothstep(.57,.86,patch));
    }
    float luma=dot(color,vec3(.2126,.7152,.0722));
    color=mix(vec3(luma),color,.67);
    color*=cool*ambient+warm*diffuse*.66*visibility(n,sun);
    float distance_to_eye=length(world_position-eye);
    float fog=smoothstep(14.0,40.0,distance_to_eye)*.68;
    color=mix(color,vec3(.24,.29,.31),fog);
    fragment=vec4(color,1.0);
}
