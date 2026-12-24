Texture2D albedoMap : register(t0);
Texture2D normalMap : register(t1);
Texture2D surfaceMap : register(t2);
Texture2D lightMap : register(t3);
Texture2D shadowMap : register(t4);

struct Out {
    float4 clip : SV_Position;
    float3 p : TEXCOORD0;
    float3 n : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 extra : TEXCOORD3; // clod: material, signed leaf coordinate, local xz
};

float moonShadow(float3 p, float3 n) {
    float4 q = mul(shadowProj, float4(p + n*.035, 1));
    float2 uv = q.xy*float2(.5,-.5) + .5;
    if (any(uv < .002) || any(uv > .998)) return 1;
    float sum = 0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            sum += shadowMap.SampleCmpLevelZero(shadowS, uv + float2(x,y)/1024.0, q.z - .0012);
    float2 edge = saturate((.5 - abs(uv-.5))*12);
    return lerp(1, sum/9, edge.x*edge.y);
}

float3 baked(float3 p) {
    float3 x = lightMap.SampleLevel(clampS, p.xz/48.0 + .5, 0).rgb;
    return x*x*4;
}

float3 applyFog(float3 color, float3 p) {
    float3 ray = p - eye.xyz;
    float dist = length(ray);
    float low = exp(-max(p.y,0)*.42);
    float drift = .6 + .8*noise2(p.xz*.22 + float2(lens.w*.16, -lens.w*.09));
    float amount = 1 - exp(-dist*fog.w*(.35 + low*drift));
    return lerp(color, fog.rgb*(.75+.5*low), amount);
}

// Stylized PBR: a stepped wrap for diffuse, GGX for highlights, plus a cool rim.
float3 shade(float3 base, float3 n, float3 p, float rough, float metal, float ao, float rim, float3 irradiance) {
    float3 v = normalize(eye.xyz - p), l = moon.xyz, h = normalize(v+l);
    float nl = dot(n,l), nv = saturate(dot(n,v)) + .001, nh = saturate(dot(n,h));
    float shadow = moonShadow(p, n);
    float ramp = lerp(saturate(nl), smoothstep(.02, .30, nl)*.62 + smoothstep(.45, .75, nl)*.38, .55);
    float a = max(rough*rough, .02), a2 = a*a;
    float d = nh*nh*(a2-1) + 1;
    float3 f0 = lerp(.04, base, metal);
    float3 fresnel = f0 + (1-f0)*pow(1 - saturate(dot(v,h)), 5);
    float3 spec = fresnel*(a2/(3.14159*d*d))/(4*max(nv,.1)*max(saturate(nl)+.1,.1));
    float3 light = float3(.56,.70,1.0)*moon.w*shadow;
    float3 color = base*(1-metal*.75)*light*ramp + min(spec,6)*light*saturate(nl);
    float bounce = .55 + .45*n.y;
    color += base*irradiance*ao*bounce + f0*irradiance*ao*(1-rough)*.6;
    color += rim*pow(saturate(1-nv), 3.2)*float3(.34,.46,.72)*(.35 + .65*shadow)*saturate(n.y*.5+.7);
    return color;
}

Out propVS(float3 p : POSITION, float3 n : NORMAL, float3 t : TEXCOORD0) {
    Out o;
    float4 local = float4(p,1);
    float3 normal = n;
    if (options.x > .5) {
        uint b = (uint)t.z;
        local = mul(bone[b], local);
        normal = mul((float3x3)bone[b], normal);
    }
    o.n = normalize(mul((float3x3)world, normal));
    o.p = mul(world, local).xyz;
    if (options.y > 0) o.p += o.n*options.y*length(eye.xyz-o.p);
    o.clip = mul(viewProj, float4(o.p,1));
    o.uv = t.xy;
    o.extra = 0;
    return o;
}
// A thing that stands still, as most games draw it: nothing but matrices, the same for all its vertices.
Out stillVS(float3 p : POSITION, float3 n : NORMAL, float3 t : TEXCOORD0) {
    Out o;
    float4 at = mul(world, float4(p,1));
    o.n = normalize(mul((float3x3)world, n));
    o.p = at.xyz;
    o.clip = mul(viewProj, at);
    o.uv = t.xy;
    o.extra = 0;
    return o;
}

float4 propPS(Out i, bool front : SV_IsFrontFace) : SV_Target {
    float3 n = normalize(i.n);
    float3 px = ddx(i.p), py = ddy(i.p);
    float2 ux = ddx(i.uv), uy = ddy(i.uv);
    float3 t = cross(py,n)*ux.x + cross(n,px)*uy.x;
    float3 b = cross(py,n)*ux.y + cross(n,px)*uy.y;
    float scale = rsqrt(max(max(dot(t,t),dot(b,b)), 1e-20));
    float3 bump = normalMap.Sample(wrapS, i.uv).xyz*2-1;
    n = normalize(t*scale*bump.x*.8 + b*scale*bump.y*.8 + n*bump.z);
    float3 base = albedoMap.Sample(wrapS, i.uv).rgb*tint.rgb;
    float3 s = surfaceMap.Sample(wrapS, i.uv).rgb;
    float3 light = baked(i.p);
    // The map is baked at ground level. Fade towards sky light higher up.
    light = lerp(light, light*.55 + float3(.05,.065,.10), saturate(i.p.y*.3));
    float3 color = shade(base, n, i.p, s.r, s.g, s.b, options.z, light) + base*tint.w;
    return float4(applyFog(color, i.p), 1);
}

float4 outlinePS(Out i) : SV_Target {
    return float4(applyFog(float3(.006,.006,.010), i.p), 1);
}

Out clodVS(float4 p : POSITION, float4 n : NORMAL, float4 flex : TEXCOORD0) {
    Out o;
    float3 local = p.xyz + float3(1,-.13,.35)*dot(flex,wind);
    o.p = mul(world, float4(local,1)).xyz;
    o.n = n.xyz;
    o.clip = mul(viewProj, float4(o.p,1));
    o.uv = p.xz;
    o.extra = float4(p.w, n.w, p.y, 0);
    return o;
}

// Same material identifiers and palette as tests/terrain, lit by the yard.
float4 clodPS(Out i) : SV_Target {
    float3 n = normalize(i.n), v = normalize(eye.xyz-i.p);
    float m = i.extra.x, t = frac(m), wet = 0, rough = .9;
    float grain = hash12(floor(i.uv*150) + floor(i.extra.z*150)*17);
    float3 base;
    if (m < 2) {
        float brush = noise2(i.uv*float2(9,34));
        wet = 1-smoothstep(.55, .8, length((i.uv-float2(-.35,.28))*float2(1.35,2.1)));
        base = float3(.17,.085,.042)*(1-.56*wet)*(.45 + .5*grain + .5*brush + .5*t);
        rough = lerp(.92, .28, wet);
    } else if (m < 3.1) {
        base = lerp(float3(.06,.055,.052), float3(.34,.30,.26), t)*(.6+.6*grain);
        rough = .72;
    } else if (m < 4) {
        base = float3(.20,.10,.045)*(.4+grain);
    } else {
        if (dot(n,v) < 0) n = -n;
        base = lerp(float3(.014,.045,.010), float3(.27,.40,.09), t*t);
        if (m >= 5) base = lerp(float3(.010,.050,.020), float3(.10,.23,.05), t)*(1+.6*(1-smoothstep(0,.07,abs(i.extra.y))));
        if (m >= 6) base = lerp(float3(.80,.52,.20), float3(.95,.92,.84), saturate(t*2.8));
        if (m >= 7) base = lerp(float3(.70,.06,.01), float3(.95,.50,.05), t);
        if (m >= 8) base = lerp(float3(.20,.03,.38), float3(.68,.34,.86), t);
        if (m >= 9) base = lerp(float3(.55,.14,.01), float3(.9,.62,.05), t);
        if (m >= 10) base = lerp(float3(.015,.06,.02), float3(.11,.29,.06), t);
        if (m >= 12) base = lerp(float3(.18,.15,.05), float3(.62,.50,.24), t);
        rough = .62;
    }
    float3 light = baked(i.p);
    float3 color = shade(base, n, i.p, rough, 0, 1, .12, light);
    if (m >= 4) color += base*float3(.56,.70,1)*moon.w*.35*saturate(dot(-n,moon.xyz))*moonShadow(i.p, -n);
    return float4(applyFog(color, i.p), 1);
}

// The sky sits on the far plane and passes LESS_EQUAL against the cleared depth.
Quad skyVS(uint id : SV_VertexID) {
    Quad o = screenVS(id);
    o.clip.z = 1;
    return o;
}
float4 skyPS(Quad i) : SV_Target {
    float2 s = i.uv*float2(2,-2) + float2(-1,1);
    float3 ray = normalize(forward.xyz + right.xyz*s.x*eye.w*screen.x/screen.y + up.xyz*s.y*eye.w);
    float2 flow = ray.xz/max(ray.y+.18,.06);
    float cloud = noise2(flow*1.1 + lens.w*.02)*.6 + noise2(flow*2.7 - lens.w*.03)*.4;
    float3 color = lerp(fog.rgb*1.05, float3(.018,.028,.062), smoothstep(-.02, .55, ray.y));
    color += smoothstep(.45, .9, cloud)*float3(.05,.065,.10)*smoothstep(0, .3, ray.y);
    float disk = dot(ray, moon.xyz);
    color += smoothstep(.9985, .9990, disk)*float3(3.2,3.4,3.6) + pow(saturate(disk), 90)*float3(.20,.25,.34);
    return float4(color, 1);
}

// Drifting mist cards and sparks. Depth tested, never written.
struct Card { float4 clip : SV_Position; float2 uv : TEXCOORD0; float3 p : TEXCOORD1; };
Card cardVS(uint id : SV_VertexID) {
    float2 c = float2(id == 1 || id == 3 || id == 4, id == 2 || id == 4 || id == 5);
    Card o;
    o.uv = c*2-1;
    o.p = float3(world._m03,world._m13,world._m23)
        + right.xyz*o.uv.x*options.x + up.xyz*o.uv.y*options.y;
    o.clip = mul(viewProj, float4(o.p,1));
    return o;
}
float4 cardPS(Card i) : SV_Target {
    float r = saturate(1 - dot(i.uv,i.uv));
    if (options.z > .5) return float4(tint.rgb*tint.w, r*r);
    float n = noise2(i.uv*2.3 + options.w + lens.w*.12)*.65 + noise2(i.uv*5.1 - lens.w*.1)*.35;
    float near = saturate((length(i.p-eye.xyz)-1.2)*.45);
    return float4(fog.rgb*1.25, r*r*n*tint.w*near*saturate(i.p.y*1.8));
}
