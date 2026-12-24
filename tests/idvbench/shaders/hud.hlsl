Texture2D font : register(t0);
cbuffer Element : register(b1) {
    float4 rect;    // center and half size in pixels
    float4 color;
    float4 source;  // font rectangle in UV
    float4 shape;   // kind, corner radius, progress, feather
};
cbuffer Surface : register(b2) { float4 surface; };

Quad hudVS(uint id : SV_VertexID) {
    float2 c = float2(id == 1 || id == 3 || id == 4, id == 2 || id == 4 || id == 5);
    Quad o;
    o.uv = c;
    float2 p = (rect.xy + (c*2-1)*rect.zw)/surface.xy;
    o.clip = float4(p*float2(2,-2) + float2(-1,1), 0, 1);
    return o;
}
float4 panelPS(Quad i) : SV_Target {
    float2 p = (i.uv*2-1)*rect.zw;
    if (shape.x > .5) { // ring with progress
        float r = length(p), outer = rect.z-1.5;
        float band = saturate(outer-r+.5)*saturate(r-(outer-shape.y)+.5);
        float turn = frac(atan2(p.x,-p.y)/6.28319 + 1);
        return float4(color.rgb, color.a*band*(turn <= shape.z ? 1 : .18));
    }
    float2 q = abs(p) - rect.zw + shape.y + 1;
    float d = length(max(q,0)) - shape.y;
    float fill = i.uv.x <= shape.z ? 1 : .22;
    return float4(color.rgb, color.a*fill*saturate(.5 - d));
}
float4 textPS(Quad i) : SV_Target {
    float a = font.SampleLevel(clampS, lerp(source.xy, source.zw, i.uv), 0).r;
    return float4(color.rgb, color.a*a);
}
float4 alphaPS(Quad i) : SV_Target { return float4(font.SampleLevel(clampS, i.uv, 0).aaa, 1); }
