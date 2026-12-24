#include <metal_stdlib>
using namespace metal;

struct Vertex { float4 point, normal, flex; };
struct Scene {
    float4x4 current, previous, shadow;
    float4 eye, light, wind, previousWind, raster;
};
struct Surface {
    float4 position [[position]];
    float4 world;
    float3 normal;
    float3 rest;
    float vein;
    float4 current, previous;
};

float4 bent(Vertex vertexData, float4 wind) {
    float gust = dot(vertexData.flex, wind);
    return float4(vertexData.point.xyz + float3(1, -0.13, 0.35)*gust, 1);
}

vertex float4 shadowVertex(uint id [[vertex_id]], device const Vertex *v [[buffer(0)]],
                           constant Scene &s [[buffer(1)]]) {
    return s.shadow * bent(v[id], s.wind);
}

vertex Surface terrainVertex(uint id [[vertex_id]], device const Vertex *v [[buffer(0)]],
                             constant Scene &s [[buffer(1)]]) {
    Surface o;
    float4 p = bent(v[id], s.wind);
    o.world = float4(p.xyz, v[id].point.w);
    o.normal = v[id].normal.xyz;
    o.rest = v[id].point.xyz;
    o.vein = v[id].normal.w;
    o.current = s.current * p;
    o.previous = s.previous * bent(v[id], s.previousWind);
    o.position = o.current;
    // Shift geometry opposite the sample location. Keep motion free of jitter.
    o.position.xy -= s.raster.zw * float2(2,-2) / s.raster.xy * o.position.w;
    return o;
}

float hash3(float3 p) {
    float3 q = fract(p * float3(.1031,.11369,.13787));
    q += dot(q, q.yzx + 19.19);
    return fract((q.x+q.y)*q.z);
}

float noise(float3 p) {
    float3 cell = floor(p), f = smoothstep(0.f, 1.f, fract(p));
    float2 layers;
    for (int z=0; z<2; ++z) {
        float3 a = cell + float3(0,0,z);
        layers[z] = mix(mix(hash3(a), hash3(a+float3(1,0,0)), f.x),
                        mix(hash3(a+float3(0,1,0)), hash3(a+float3(1,1,0)), f.x), f.y);
    }
    return mix(layers.x, layers.y, f.z);
}

float visibility(float3 p, depth2d<float> map, constant Scene &s) {
    float3 q = (s.shadow * float4(p,1)).xyz;
    float2 uv = q.xy*float2(.5,-.5)+.5;
    if (any(abs(q.xy) >= .99)) return 1;
    constexpr sampler cmp(filter::linear, compare_func::less_equal);
#ifdef GRAPHICS_SUPER
    // Estimate the blocker distance before widening the penumbra. Use a
    // stationary spiral so fine shadows stay attached to the wind-blown stems.
    constexpr sampler point(filter::nearest);
    float2 step = float2(1,0);
    float2x2 turn(float2(-.737369,.67549),float2(-.67549,-.737369));
    float gap = 0, blockers = 0;
    for (int i=0; i<10; ++i) {
        step = turn*step;
        float dz = q.z-map.sample(point,uv+step*(i+.5f)/4096.f);
        if (dz>.00045) { gap += dz; blockers++; }
    }
    float radius = clamp(1.25+gap*190/max(1.f,blockers),1.25f,11.f);
    float sum = 0;
    for (int i=0; i<20; ++i) {
        step = turn*step;
        float r = sqrt((i+.5f)/20)*radius;
        sum += map.sample_compare(cmp,uv+step*r/4096.f,q.z-.00018-.000053*r);
    }
    return sum/20;
#else
    float sum = 0;
    for (int y=-1; y<=1; ++y)
        for (int x=-1; x<=1; ++x)
            sum += map.sample_compare(cmp, uv, q.z-.00020, int2(x,y));
    return sum/9;
#endif
}

#ifdef GRAPHICS_SUPER
// Reuse the light-space canopy for both shafts in the air and pools on the ground.
float canopyLight(float3 p,float3 l) {
    float3 c = p-l*(p.y/l.y);
    return smoothstep(.27,.62,noise(c*1.93)*.72+noise(c*5.3)*.28);
}

// A bead is a spherical cap in the tangent plane. The cell is selected before
// deformation, so reflected glints move with the leaf rather than the camera.
float3 dew(float3 p, float3 n, float3 v, float3 l, float sun, float3 base) {
    float3 cell = floor(p*32);
    float3 local = fract(p*32)-.5;
    float h = hash3(cell);
    float radius = .054+.246*h*h*h;
    float3 xy = local-n*dot(local,n);
    float d = length(xy)/radius;
    if (d>=1 || abs(dot(local,n))>.24 || n.y<.06) return base;
    float3 cap = normalize(n*sqrt(max(.01f,1-d*d))+xy/radius);
    float3 reflected = reflect(-v,cap);
    float fresnel = .045+.86*pow(1-saturate(dot(cap,v)),4.f);
    float3 sky = mix(float3(.015,.042,.009),float3(.62,.79,1),smoothstep(.05,.47,reflected.y));
    float sparkle = pow(saturate(dot(reflected,l)),52.f);
    float caustic = pow(saturate(dot(-xy/radius,l)),4.f);
    float3 water = base*(.58+caustic*3.2*sun) + sky*fresnel + sun*sparkle*6;
    return mix(base,water,1-smoothstep(.83,1.,d));
}

float3 woodland(float3 ray, float3 light, float3 forest) {
    // Several scales of gaps in an out-of-focus canopy behind the clearing.
    float warmth = pow(saturate(dot(ray,light)),3.f);
    float3 sky = mix(float3(.09,.22,.24),float3(1,.78,.38),warmth);
    float bark = smoothstep(.25,.48,noise(ray*float3(21,2.6,21)+1.2));
    float cover = noise(ray*12)*.52+noise(ray*33)*.48;
    float gaps = smoothstep(.70,.88,noise(ray*92)) * smoothstep(.44,.69,cover);
    float3 distant = forest*float3(.56,.83,.80) + sky*(.10+gaps*3.1);
    return mix(float3(.008,.022,.020),distant,.12+.88*bark);
}
#endif

struct Targets { float4 color [[color(0)]]; float2 motion [[color(1)]]; };
fragment Targets material(Surface o [[stage_in]], constant Scene &s [[buffer(1)]],
                          constant float2 &settings [[buffer(2)]],
                          depth2d<float> map [[texture(0)]]) {
    float3 p = o.world.xyz, n = normalize(o.normal);
    float3 v = normalize(s.eye.xyz-p), l = s.light.xyz;
    float m = o.world.w, wet = 0;
    bool enhanced = settings.x > .5;
    float grain = noise(o.rest*164), coarse = noise(o.rest*18);
    float micro = noise(o.rest*366);
    float flecks = noise(o.rest*67);
    float3 albedo;
    float ao = 1, transmit = 0, wax = 0;
    float3 emission = 0;
    if (m < .5) {
        // The surrounding mossy forest floor also provides bright defocused highlights.
        float r = length(p.xz*float2(.68,.95));
        float pools = noise(p*1.75)*.7 + noise(p*4.7)*.3;
        float moss = smoothstep(.2,.73,pools+.18*coarse);
        ao = .14 + .86*smoothstep(.93,1.43,r);
        albedo = mix(float3(.054,.023,.012),float3(.082,.148,.031),moss);
        albedo *= (.12+1.85*flecks*grain+.44*coarse)*(.28+1.8*pools*pools);
        float distance = length(p.xz);
        float blend = smoothstep(1.86,3.8,distance);
        // Compress the distant ground into a canopy reflection to avoid undersampling
        // high-frequency soil at grazing angles.
        float3 canopy = enhanced ? -v*4.2 : float3(3*p.xz/max(.1f,distance), 4.8/(distance+.1));
        float cover = noise(canopy*2.2)*.68 + noise(canopy*5.9)*.32;
        float sparkle = smoothstep(.78,.98,noise(canopy*12.7));
        float3 forest = mix(float3(.004,.011,.009),float3(.102,.148,.054),pow(cover,2.f));
        forest += float3(.86,.64,.32)*sparkle*smoothstep(.36,.62,cover);
        forest += float3(.13,.12,.055)*smoothstep(.61,.87,cover);
        if (enhanced) {
            float opening = smoothstep(.37,.76,cover) * (.35+.65*noise(canopy*4.6));
            float glow = pow(saturate(dot(-v,l)),3.f);
            forest = mix(float3(.004,.012,.011),float3(.092,.176,.046),cover*cover);
            forest += float3(.46,.59,.41)*opening*opening;
            forest += float3(2.3,1.8,.98)*sparkle*opening;
            forest *= .38+glow*3.5;
#ifdef GRAPHICS_SUPER
            forest = woodland(-v,l,forest);
#endif
        }
        albedo *= 1-blend;
        emission = blend*forest;
    } else if (m < 1.5) {
        float d = length((p.xz-float2(-.35,.28))*float2(1.35,2.1));
        wet = 1-smoothstep(.53,.82,d+.4*(coarse-.5));
        float strata = noise(p*float3(8,24,8)+2*flecks*.09);
        albedo = mix(float3(.044,.015,.006),float3(.30,.125,.043),strata);
        albedo *= (.16 + .92*flecks + .71*micro)*(.32+1.1*grain)*(1-.58*wet);
        albedo *= .83+fract(m)*1.3;
        albedo += float3(.36,.22,.09)*smoothstep(.77,.90,grain)*flecks;
        float3 grit = float3(flecks,grain,micro)-.5;
        n = normalize(n+grit*mix(.67,.16,wet));
        ao = .44+.56*smoothstep(.0,.4,p.y);
        if (enhanced) {
            float moss = smoothstep(.52,.73,coarse*.25+noise(p*4.2)*.53+flecks*.22);
            moss *= smoothstep(.16,.57,p.y)*(1-wet)*smoothstep(.0,.55,n.y);
            albedo = mix(albedo,float3(.092,.139,.023)*(.18+1.65*grain),moss);
#ifdef GRAPHICS_SUPER
            float pockets = noise(p*42+flecks*.28);
            float loam = smoothstep(.24,.72,pockets*.64+micro*.36);
            albedo *= mix(float3(.41,.36,.32),float3(1.32,1.35,1.19),loam);
            float lichens = smoothstep(.53,.72,noise(p*6.2)*.65+.35*flecks);
            float3 velvet = mix(float3(.013,.036,.009),float3(.21,.31,.041),grain*grain);
            albedo = mix(albedo,velvet,lichens*(1-wet)*smoothstep(.11,.55,p.y));
#endif
        }
    } else if (m < 3.5) {
        if (m>3.1) albedo = float3(.28,.128,.046)*(.3+grain);
        else {
            albedo = mix(float3(.043,.037,.032),float3(.34,.30,.24),m-2);
            albedo *= (.36+.9*coarse+.45*grain)*(.39+.74*flecks+.43*micro);
            albedo += float3(.23,.21,.18)*smoothstep(.7,.75,noise(p*float3(19,34,27)))*grain;
            n = normalize(n+.30*(float3(flecks,grain,micro)-.5));
        }
        ao = .42+.58*smoothstep(.0,.075,p.y);
    } else {
        float t = fract(m), u = abs(o.vein);
        if (dot(n,v) < 0) n = -n;
        if (m < 5) {
            albedo = mix(float3(.009,.025,.004),float3(.32,.44,.048),t*t);
            ao = .39+.61*t;
        } else if (m < 6) {
            float vein = smoothstep(.88,.996,cos((t-.16*u-.036*u*u)*69));
            float spine = 1-smoothstep(.0,.058,u);
            albedo = mix(float3(.008,.058,.015),float3(.108,.285,.026),t);
            albedo *= .75+.22*vein+.85*spine+.26*grain+.17*flecks;
            n = normalize(n+float3(0,.16*vein,.09*grain));
        } else if (m < 10) {
            if (m < 7) albedo = mix(float3(.66,.29,.044),float3(.98,.93,.83),saturate(t*3.4));
            else if (m < 8) albedo = mix(float3(.65,.034,.002),float3(1,.60,.012),t);
            else if (m < 9) albedo = mix(float3(.125,.014,.25),float3(.71,.29,.80),t);
            else albedo = mix(float3(.47,.084,.001),float3(.99,.56,.008),t*micro*1.7);
            albedo *= .82+.12*cos(36*u+3*t)+.21*grain;
        } else if (m < 11) {
            albedo = mix(float3(.009,.042,.014),float3(.115,.284,.038),t);
        } else {
            albedo = mix(float3(.113,.094,.016),float3(.61,.45,.18),t);
        }
        if (enhanced) {
            float mottling = noise(o.rest*8.5);
            if (m < 5) {
                albedo = mix(float3(.012,.031,.008),float3(.22,.34,.047),t*t);
                float straw = smoothstep(.56,.75,mottling*.62+t*.38);
                albedo = mix(albedo,float3(.49,.277,.065),straw);
                albedo *= .78+.32*coarse+.18*grain+.12*cos(15*u);
                wax = .25;
            } else if (m < 6 || (m >= 10 && m < 11)) {
                // Veins fan outward from the midrib. Keep all pigment in rest space.
                float branch = t-.27*u-.047*u*u+.008*flecks;
                float rib = exp(-u*u*540);
                float vein = pow(.5+.5*cos(57*branch),17.f)*(1-u);
                float veinlets = pow(.5+.5*cos(182*branch+5*grain),6.f);
                float rim = smoothstep(.90,1.,u);
                albedo = mix(float3(.009,.046,.012),float3(.119,.283,.029),mottling*.58+t*.42);
                albedo *= .60+.48*coarse+.20*grain+.18*flecks;
                albedo += float3(.095,.132,.024)*(.72*rib+.43*vein+.13*veinlets+.47*rim);
                if (m >= 10) {
                    float band = 1-smoothstep(.016,.099,abs(t-.47-.16*u+.018*grain));
                    albedo += float3(.072,.106,.045)*band;
                }
                albedo = mix(albedo,float3(.205,.073,.017),smoothstep(.70,.87,coarse+.18*grain)*rim);
                n = normalize(n+.135*(float3(grain,vein,flecks)-.5));
                wax = .72;
            } else if (m < 9) {
                albedo *= .82+.18*coarse+.13*micro+.09*cos(u*25+t*7);
                wax = .18;
            }
        }
        transmit = saturate(dot(-n,l))*(.52+.48*pow(saturate(dot(-l,v)),3.f));
    }
    float vis = visibility(p+n*.0015, map, s);
#ifdef GRAPHICS_SUPER
    vis *= .20+.8*canopyLight(p,l);
#else
    if (enhanced) {
        float3 canopy = p-l*(p.y/l.y);
        float shade = noise(canopy*1.93)*.72+noise(canopy*5.3)*.28;
        vis *= .34+.66*smoothstep(.23,.56,shade);
    }
#endif
    float sun = vis*saturate(dot(n,l));
    float spec = pow(saturate(dot(n,normalize(v+l))), mix(26.f,86.f,wet));
    float3 ambient = mix(float3(.108,.071,.042),float3(.285,.36,.49),saturate(n.y*.5+.5));
    float3 direct = float3(2.85,2.19,1.26)*(sun+vis*transmit);
    if (enhanced) {
        float facing = saturate(dot(n,v));
        float forward = pow(saturate(dot(-l,v)),4.f);
        float3 bounce = mix(float3(.186,.108,.05),float3(.074,.123,.048),smoothstep(.24,.75,p.y));
        ambient = mix(bounce,float3(.275,.375,.50),saturate(n.y*.55+.5));
        if (m >= 4) {
            float back = saturate(dot(-n,l)*.77+.23);
            float scatter = (m < 6 || m >= 10) ? .84 : .49;
            float3 transmission = float3(1.25,1.04,.54)*scatter*back*(.72+1.8*forward);
            direct = float3(3.7,2.93,1.94)*vis*(saturate((dot(n,l)+.14)/1.14)+transmission);
            float rim = pow(1-facing,3.f);
            float sheen = pow(saturate(dot(n,normalize(v+l))),63.f);
            emission += wax*(float3(.44,.49,.55)*rim*ao*.24 + float3(1,.86,.58)*vis*sheen*.34);
        } else {
            float sheen = pow(1-facing,4.f);
            float reflected = smoothstep(.24,.69,noise(reflect(-v,n)*5.5));
            emission += wet*float3(.095,.126,.11)*reflected*(.19+sheen);
            direct *= 1.14;
        }
    }
#ifdef GRAPHICS_SUPER
    float edgeLight = pow(1-saturate(dot(n,v)),3.f);
    float ndl = dot(n,l);
    float backlit = saturate(-ndl*.76+.24);
    float forward = pow(saturate(dot(-l,v)),3.f);
    ambient *= float3(.74,.90,1.09);
    if (m >= 4) {
        float u = abs(o.vein), t = fract(m);
        float petal = float(m>=6 && m<9);
        float flank = smoothstep(.76,.99,u);
        float thickness = .4+.7*flecks+.33*grain+.45*(1-smoothstep(.0,.13,u));
        float3 tint = mix(float3(.32,.51,1.38),float3(.36,.47,.57),petal);
        float3 transmission = exp(-thickness*tint)*backlit*(1.0+2.25*forward);
        direct = float3(4.6,3.74,2.6)*vis*(saturate(.89*ndl+.11)+transmission);
        if (petal>0) {
            float stria = .5+.5*cos(54*o.vein+7*t+3*flecks);
            albedo *= (.79+.26*stria+.19*grain)*mix(.77,1.12,smoothstep(.12,.68,t));
        }
        if (m<6 || m>=10) {
            float age = noise(o.rest*6.7);
            albedo *= mix(float3(.5,.83,1.28),float3(1.21,1.04,.68),age);
        }
        emission += float3(1,.79,.37)*vis*(.025+.32*forward)*backlit*(flank+.77*edgeLight);
    } else {
        direct *= float3(1.55,1.41,1.23);
        // Wet patches use a tighter GGX microfacet lobe than dry clay.
        float a2 = mix(.17,.009,wet);
        float ndh = saturate(dot(n,normalize(v+l)));
        float ndv = saturate(dot(n,v));
        float denom = ndh*ndh*(a2-1)+1;
        float D = a2/(M_PI_F*denom*denom);
        float k = .5*sqrt(a2);
        float G = 1/(4*mix(ndv,1.f,k)*mix(saturate(ndl),1.f,k));
        emission += float3(1,.85,.61)*D*G*.12*sun;
        emission += wet*float3(.095,.14,.18)*edgeLight;
        spec *= .27;
    }
#endif
    float3 color = albedo*(ambient*ao + direct);
    color += spec*((m>=4 ? .079 : .018)+1.63*wet)*sun;
    color += float3(.097,.052,.025)*ao*albedo*saturate(n.z);
    color += wet*float3(.19,.23,.27)*pow(1-saturate(dot(n,v)),3.f)*(enhanced ? .16 : 1.);
    color += emission;
#ifdef GRAPHICS_SUPER
    if ((m>=5 && m<6) || (m>=10 && m<11)) color = dew(o.rest,n,v,l,vis,color);
#endif
    if (enhanced) {
        // Integrate sunlit mist between the surface and the camera. The shadow
        // map bounds the near field. Outside it the canopy attenuates the sun.
        constexpr sampler cmp(filter::linear, compare_func::less_equal);
        float3 start = (s.shadow*float4(s.eye.xyz,1)).xyz;
        float3 end = (s.shadow*float4(p,1)).xyz;
        float scatter = 0;
#ifdef GRAPHICS_SUPER
        // The canopy varies more slowly than the shadow map. Share each
        // canopy estimate across three consecutive shadow samples.
        float canopy = 0;
#endif
        for (int i=0; i<12; ++i) {
            float3 q = mix(start,end,(i+.5f)/12.f);
            float2 uv = q.xy*float2(.5,-.5)+.5;
            float lit = all(abs(q.xy)<.99) ? map.sample_compare(cmp,uv,q.z-.0002) : .28;
#ifdef GRAPHICS_SUPER
            if (i%3==0) canopy = canopyLight(mix(s.eye.xyz,p,(i+1.5f)/12.f),l);
            lit *= canopy;
#endif
            scatter += lit;
        }
        float haze = 1-exp(-.011*length(s.eye.xyz-p));
#ifdef GRAPHICS_SUPER
        float phase = pow(saturate(dot(l,-v)),3.f);
        color = mix(color,float3(.048,.113,.122),haze);
        color += float3(1,.78,.43)*haze*(scatter/12.f)*(.13+2.75*phase);
#else
        float phase = pow(saturate(dot(l,-v)),5.f);
        color = mix(color,float3(.13,.16,.14),haze);
        color += float3(1,.85,.54)*haze*(scatter/12.f)*(.09+1.22*phase);
#endif
    }
    float2 delta = o.previous.xy/o.previous.w - o.current.xy/o.current.w;
    return {float4(color,wet), delta*float2(.5,-.5)*s.raster.xy};
}

vertex float4 screen(uint id [[vertex_id]]) {
    return float4(id==1 ? 3 : -1, id==2 ? 3 : -1, 0, 1);
}

fragment float4 display(float4 pixel [[position]], texture2d<float> source [[texture(0)]]) {
    constexpr sampler linearClamp(filter::linear, address::clamp_to_edge);
    float3 rgb = source.sample(linearClamp, pixel.xy/float2(1920,1080)).rgb;
    return float4(saturate(rgb), 1);
}

float distanceFromDepth(float d) { return 8.f / (40.f - d*39.8f); }

float2 spiralStep(float2 dir) {
    return float2(-.73736888*dir.x-.67549029*dir.y,.67549029*dir.x-.73736888*dir.y);
}

// Depth-aware gathering in scene-linear light. The focus band includes the
// front leaves and wet soil. Reject nearer occluders when filtering the ground.
fragment float4 lens(float4 pixel [[position]], texture2d<float> source [[texture(0)]],
                     depth2d<float> depths [[texture(1)]], constant Scene &s [[buffer(1)]],
                     constant float2 &settings [[buffer(2)]],
                     constant float &gain [[buffer(0)]]) {
    constexpr sampler nearest(filter::nearest, address::clamp_to_edge);
    constexpr sampler linearClamp(filter::linear, address::clamp_to_edge);
    float2 uv = pixel.xy/s.raster.xy;
    float z = distanceFromDepth(depths.sample(nearest,uv));
    float focus = settings.y;
    float coc = clamp((abs(focus/z-1.f)-.106)*32.f,0.f,26.f);
#ifdef GRAPHICS_SUPER
    // Widen the front focus band while keeping a round, soft background.
    coc = clamp((abs(focus/z-1.f)-.143)*(z<focus ? 21.f : 49.f),0.f,34.f);
#endif
    float4 center = source.sample(nearest,uv);
    float3 sum = center.rgb;
    float weight = 1;
    float3 bounce = 0;
    float occlusion = 0;
    float2 inv = float2(.5625,1)/1080.f;
#ifdef GRAPHICS_SUPER
    constexpr int taps = 80;
#else
    constexpr int taps = 48;
#endif
    // Contact shading and blur use the same spiral but have independent
    // footprints. Skip the entire gather when its contribution is zero.
    float close = 1-smoothstep(focus+.71,focus+2.61,z);
    if (settings.x > .5 && close > 0) {
        float2 dir = float2(1,0);
        for (int k=0; k<24; ++k) {
            dir = spiralStep(dir);
            float2 tap = uv+dir*inv*(2+k*.95);
            float sampleZ = distanceFromDepth(depths.sample(nearest, tap));
            float dz = z-sampleZ;
            float contact = smoothstep(.005,.045,dz)*(1-smoothstep(.07,.24,dz));
            occlusion += contact;
            bounce += min(source.sample(nearest,tap).rgb,1.5f)*contact;
        }
    }
    if (coc > .28) {
        float2 dir = float2(1,0);
        for (int k=0; k<taps; ++k) {
            dir = spiralStep(dir);
            float r = sqrt((k+.5)/float(taps));
            float2 st = uv + dir*inv*coc*r;
            float sampleZ = distanceFromDepth(depths.sample(nearest,st));
            float w = smoothstep(-.20,.0,sampleZ-z+z*(z>5 ? .23 : .053));
            sum += source.sample(linearClamp,st).rgb*w;
            weight += w;
        }
    }
    float3 rgb = sum/weight;
    if (settings.x > .5) {
        rgb *= max(.28, 1-.053*occlusion*close);
        rgb += bounce*close*.042*sqrt(max(rgb,0.f));
        // Trace a short screen-space reflection on wet soil only. Reconstruct a
        // view-space normal from the depth slope and reject off-screen hits.
        if (center.a > .05) {
            float2 scale = float2(16.f/9.f,-1.f)*tan(.308f)*2.f;
            float3 ray = float3((uv-.5)*scale,-1);
            float3 origin = ray*z;
            float2 step = 1/s.raster.xy;
            float2 dx = float2(step.x,0), dy = float2(0,step.y);
            float3 px = float3((uv+dx-.5)*scale,-1)*distanceFromDepth(depths.sample(nearest,uv+dx));
            float3 py = float3((uv+dy-.5)*scale,-1)*distanceFromDepth(depths.sample(nearest,uv+dy));
            float3 normal = normalize(cross(py-origin,px-origin));
            float3 reflected = reflect(normalize(ray),normal);
            for (int i=1; i<=20; ++i) {
                float3 pos = origin+reflected*(.018*i+.002*i*i);
                float2 st = pos.xy/(-pos.z*scale)+.5;
                if (pos.z >= -.2 || any(st<=0) || any(st>=1)) break;
                float gap = -pos.z-distanceFromDepth(depths.sample(nearest,st));
                if (gap > .002 && gap < .042) {
                    float edge = smoothstep(.0,.08,min(.5-abs(st.x-.5),.5-abs(st.y-.5)));
                    float fresnel = pow(1-saturate(dot(normal,normalize(-ray))),4.f);
                    rgb += min(source.sample(linearClamp,st).rgb,1.f)*edge*center.a*(.038+.25*fresnel);
                    break;
                }
            }
        }
    }
    float2 screenPos = uv-.5;
    rgb *= 1.47*(1-.97*dot(screenPos,screenPos));
    if (settings.x > .5) {
        // ACES filmic fit with a gently lifted toe.
#ifdef GRAPHICS_SUPER
        rgb = rgb*.72+.008;
#else
        rgb = rgb*.73+.014;
#endif
        rgb = saturate(rgb*(2.51*rgb+.03)/(rgb*(2.43*rgb+.59)+.14));
    } else {
        rgb = rgb*(1.89*rgb+.47)/(rgb*(1.84*rgb+.93)+.48);
    }
    return float4(rgb,1)*gain;
}
