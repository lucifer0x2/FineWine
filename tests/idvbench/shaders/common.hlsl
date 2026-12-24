// Prepended to every shader. Column-major matrices, right-handed world, forward depth.
cbuffer Frame : register(b0) {
    float4x4 viewProj, shadowProj;
    float4 eye;       // xyz, vertical tangent of half the field of view
    float4 moon;      // direction to the light, intensity
    float4 fog;       // color, density
    float4 wind;      // two travelling waves, as in the terrain demo
    float4 screen;    // scene size, reciprocal size
    float4 lens;      // near, far, focus distance, time
    float4 right, up, forward;
};
cbuffer Object : register(b1) {
    float4x4 world;
    float4 tint;      // color, emission
    float4 options;   // skinned, outline width, rim, character irradiance flag
};
cbuffer Bones : register(b2) { float4x4 bone[6]; };

SamplerState wrapS : register(s0);
SamplerState clampS : register(s1);
SamplerComparisonState shadowS : register(s2);

struct Quad { float4 clip : SV_Position; float2 uv : TEXCOORD0; };

float viewDepth(float d) { return lens.x*lens.y/(lens.y - d*(lens.y-lens.x)); }
float hash12(float2 p) { return frac(sin(dot(p, float2(12.9898,78.233)))*43758.547); }
float noise2(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f*f*(3-2*f);
    return lerp(lerp(hash12(i), hash12(i+float2(1,0)), f.x),
                lerp(hash12(i+float2(0,1)), hash12(i+float2(1,1)), f.x), f.y);
}

Quad screenVS(uint id : SV_VertexID) {
    Quad o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.clip = float4(o.uv*float2(2,-2) + float2(-1,1), 0, 1);
    return o;
}
