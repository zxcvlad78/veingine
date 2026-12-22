#version 330 core
in vec3 tint;
in vec3 surface_normal;
in vec3 world_position;
in vec4 light_position;
uniform int lit;
uniform int shadow_pass;
uniform sampler2D shadow_map;
uniform vec3 eye;
uniform vec3 sun_direction, light_parameters, warm_color, cool_color, fog_color, grain_weights, soil_color, soil_parameters;
uniform vec4 fog_parameters;
uniform vec2 shadow_bias, texture_frequency;
out vec4 fragment;
float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float noise(vec2 p){
    vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+vec2(1)),f.x),f.y);
}
float visibility(vec3 n,vec3 sun){
    vec3 uv=light_position.xyz/light_position.w*0.5+0.5;
    if(any(lessThan(uv,vec3(0)))||any(greaterThan(uv,vec3(1))))return 1.0;
    float bias=max(shadow_bias.x,shadow_bias.y*(1.0-max(dot(n,sun),0.0)));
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
    vec3 sun=normalize(sun_direction);
    float diffuse=max(dot(n,sun),0.0);
    float ambient=light_parameters.x+light_parameters.y*max(n.y,0.0);
    vec3 warm=warm_color;
    vec3 cool=cool_color;
    vec3 color=tint;
    if(lit==2){
        float grain=noise(world_position.xz*texture_frequency.x);
        float patch=noise(world_position.xz*texture_frequency.y);
        color*=grain_weights.x+grain_weights.y*grain+grain_weights.z*patch;
        color=mix(color,soil_color,soil_parameters.x*smoothstep(soil_parameters.y,soil_parameters.z,patch));
    }
    float luma=dot(color,vec3(.2126,.7152,.0722));
    color=mix(vec3(luma),color,fog_parameters.w);
    color*=cool*ambient+warm*diffuse*light_parameters.z*visibility(n,sun);
    float distance_to_eye=length(world_position-eye);
    float fog=smoothstep(fog_parameters.x,fog_parameters.y,distance_to_eye)*fog_parameters.z;
    color=mix(color,fog_color,fog);
    fragment=vec4(color,1.0);
}
