Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);
Texture2D t3 : register(t3);
Texture2D t4 : register(t4);

float3 toneMap(float3 x) { // Hable-style fit with a slightly lifted toe
    x *= 1.55;
    return saturate((x*(2.35*x+.04))/(x*(2.28*x+.62)+.13));
}
float luma(float3 c) { return dot(c, float3(.2126,.7152,.0722)); }
float edgeLuma(int2 p) { return sqrt(luma(toneMap(t0.Load(int3(p,0)).rgb))); }

// ---- Ambient occlusion from the scene depth, half resolution
float3 position(float2 uv, float z) {
    float2 s = uv*float2(2,-2) + float2(-1,1);
    return float3(s.x*eye.w*screen.x/screen.y, s.y*eye.w, -1)*z;
}
float4 ssaoPS(Quad i) : SV_Target {
    int2 at = int2(i.uv*screen.xy);
    float d = t0.Load(int3(at,0)).r;
    if (d >= 1) return 1;
    float z = viewDepth(d);
    float3 p = position(i.uv, z);
    float zx = viewDepth(t0.Load(int3(at+int2(1,0),0)).r), zy = viewDepth(t0.Load(int3(at+int2(0,1),0)).r);
    float wx = viewDepth(t0.Load(int3(at-int2(1,0),0)).r), wy = viewDepth(t0.Load(int3(at-int2(0,1),0)).r);
    float3 dx = abs(zx-z) < abs(z-wx) ? position(i.uv+float2(screen.z,0),zx)-p : p-position(i.uv-float2(screen.z,0),wx);
    float3 dy = abs(zy-z) < abs(z-wy) ? position(i.uv+float2(0,screen.w),zy)-p : p-position(i.uv-float2(0,screen.w),wy);
    float3 n = normalize(cross(dy,dx));
    float turn = 6.2832*frac(52.9829*frac(dot(floor(i.clip.xy), float2(.06711,.00584))));
    float radius = .55, reach = min(radius/(z*eye.w*2), .12), sum = 0;
    for (int k = 0; k < 14; ++k) {
        float a = turn + k*2.399963, r = sqrt((k+.5)/14.0)*reach;
        float2 uv = i.uv + float2(cos(a)*screen.y/screen.x, sin(a))*r;
        float3 v = position(uv, viewDepth(t0.SampleLevel(clampS, uv, 0).r)) - p;
        float q = dot(v,v);
        sum += saturate(dot(v,n)/sqrt(q+1e-5) - .10)*saturate(1 - q/(radius*radius));
    }
    return saturate(1 - sum/14*2.3);
}
float4 ssaoBlurPS(Quad i) : SV_Target {
    float2 texel = screen.zw*2;
    float z = viewDepth(t1.SampleLevel(clampS, i.uv, 0).r), sum = 0, total = 0;
    for (int y = -2; y <= 1; ++y)
        for (int x = -2; x <= 1; ++x) {
            float2 uv = i.uv + (float2(x,y)+.5)*texel;
            float w = saturate(1 - abs(viewDepth(t1.SampleLevel(clampS, uv, 0).r)-z)*4/z) + .001;
            sum += t0.SampleLevel(clampS, uv, 0).r*w;
            total += w;
        }
    return sum/total;
}
float4 ssaoApplyPS(Quad i) : SV_Target {
    float ao = t0.SampleLevel(clampS, i.uv, 0).r;
    return float4(lerp(float3(.10,.10,.16), 1, ao), 1);
}

// ---- HDR bloom chain
float4 brightPS(Quad i) : SV_Target {
    float3 c = min(t0.SampleLevel(clampS, i.uv, 0).rgb, 24);
    float y = max(c.r, max(c.g, c.b));
    return float4(c*saturate((y-.85)/max(y,.001)), 1);
}
float4 downPS(Quad i) : SV_Target {
    float2 d = fwidth(i.uv)*.5;
    float3 c = t0.SampleLevel(clampS, i.uv+d*float2(-1,-1), 0).rgb + t0.SampleLevel(clampS, i.uv+d*float2(1,-1), 0).rgb
             + t0.SampleLevel(clampS, i.uv+d*float2(-1,1), 0).rgb + t0.SampleLevel(clampS, i.uv+d, 0).rgb;
    return float4(c*.25, 1);
}
float4 upPS(Quad i) : SV_Target {
    float2 d = fwidth(i.uv)*1.4;
    float3 c = t0.SampleLevel(clampS, i.uv, 0).rgb*2;
    c += t0.SampleLevel(clampS, i.uv+float2(d.x,0), 0).rgb + t0.SampleLevel(clampS, i.uv-float2(d.x,0), 0).rgb;
    c += t0.SampleLevel(clampS, i.uv+float2(0,d.y), 0).rgb + t0.SampleLevel(clampS, i.uv-float2(0,d.y), 0).rgb;
    return float4(c/6*.8, 1);
}

// ---- Bokeh depth of field, half resolution. Alpha stores the blur radius.
float confusion(float z) {
    float far = saturate((z-lens.z*1.25)/(lens.z*3.5)), close = saturate((lens.z*.55-z)/(lens.z*.5));
    return max(far*.8, close);
}
float4 bokehPS(Quad i) : SV_Target {
    float center = confusion(viewDepth(t1.SampleLevel(clampS, i.uv, 0).r));
    float4 sum = float4(min(t0.SampleLevel(clampS, i.uv, 0).rgb, 16), 1);
    for (int k = 1; k < 26; ++k) {
        float a = k*2.399963, r = sqrt(k/26.0);
        float2 uv = i.uv + float2(cos(a)*screen.y/screen.x, sin(a))*r*.0105;
        float c = confusion(viewDepth(t1.SampleLevel(clampS, uv, 0).r));
        float w = saturate((max(c,center*.35) - r*.9)*6 + .5)*(c > .01);
        sum += float4(min(t0.SampleLevel(clampS, uv, 0).rgb, 16), 1)*w;
    }
    return float4(sum.rgb/sum.a, center);
}

// ---- Morphological antialiasing with the SMAA pass structure (edges, weights,
// blend). Coverage is analytic, so no lookup textures from the original are used.
float4 edgePS(Quad i) : SV_Target {
    int2 p = int2(i.clip.xy);
    float c = edgeLuma(p), l = edgeLuma(p-int2(1,0)), t = edgeLuma(p-int2(0,1));
    float r = edgeLuma(p+int2(1,0)), b = edgeLuma(p+int2(0,1));
    float2 delta = abs(c - float2(l,t));
    float most = max(max(delta.x,delta.y), max(abs(c-r),abs(c-b)));
    return float4(step(.07, delta)*step(most*.5, delta), 0, 0);
}
// Walk along an edge. Returns the distance and on which side the line turns.
float2 walk(int2 p, int2 dir, int2 across, bool vertical) {
    int k = 0;
    float go = 1;
    for (int s = 0; s < 8; ++s) {
        int2 q = p + dir*(s+1);
        float2 e = t0.Load(int3(q,0)).rg;
        go *= vertical ? e.r : e.g;
        k += go > .5;
    }
    int2 end = p + dir*k + max(dir, 0);
    float2 here = t0.Load(int3(end,0)).rg, over = t0.Load(int3(end-across,0)).rg;
    float inside = vertical ? here.g : here.r, outside = vertical ? over.g : over.r;
    return float2(k, inside - outside);
}
float2 coverage(int2 p, bool vertical) {
    int2 along = vertical ? int2(0,1) : int2(1,0), across = vertical ? int2(1,0) : int2(0,1);
    float2 a = walk(p, -along, across, vertical), b = walk(p, along, across, vertical);
    float len = a.x+b.x+1;
    float2 near = a.x <= b.x ? a : b;
    float area = saturate(.5 - (near.x+.5)/len);
    return float2(near.y > .5 ? area : 0, near.y < -.5 ? area : 0);
}
float4 weightPS(Quad i) : SV_Target {
    int2 p = int2(i.clip.xy);
    float2 e = t0.Load(int3(p,0)).rg;
    float4 w = 0;
    if (e.g > .5) w.rg = coverage(p, false);
    if (e.r > .5) w.ba = coverage(p, true);
    return w;
}

// ---- Final composite. It reads the scene color and the scene depth together,
// which is the pairing that DXMT's Identity V matcher looks for.
float4 compositePS(Quad i) : SV_Target {
    int2 p = int2(i.uv*screen.xy);
    float2 up = t3.Load(int3(p,0)).rb;
    float4 w = float4(up.x, t3.Load(int3(p+int2(0,1),0)).g, up.y, t3.Load(int3(p+int2(1,0),0)).a);
    float2 shift = max(w.x,w.y) >= max(w.z,w.w) ? float2(0, w.y-w.x) : float2(w.w-w.z, 0);
    float3 color = t0.SampleLevel(clampS, i.uv + shift*screen.zw, 0).rgb;
    float d = t1.SampleLevel(clampS, i.uv, 0).r;
    float4 soft = t4.SampleLevel(clampS, i.uv, 0);
    color = lerp(color, soft.rgb, smoothstep(.06, .30, max(confusion(viewDepth(d)), soft.a*.5)));
    color += t2.SampleLevel(clampS, i.uv, 0).rgb*.14;
    color = toneMap(color);
    float y = luma(color);
    color = lerp(y, color, .86)*lerp(float3(.93,.98,1.10), float3(1.06,1.0,.92), smoothstep(.05,.75,y));
    float2 q = i.uv-.5;
    color *= 1 - .85*smoothstep(.16, .62, dot(q,q)*1.35);
    color = pow(saturate(color), 1/2.2);
    return float4(color + (hash12(i.clip.xy)-.5)/255, 1);
}

// ---- Capture only: linear view depth for offline comparison
float4 depthPS(Quad i) : SV_Target { return viewDepth(t0.Load(int3(int2(i.clip.xy),0)).r); }
