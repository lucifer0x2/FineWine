// Draws the captured characters over the depth of the finished scene, see CharacterPass.hpp. What agrees with the depth is
// in the picture: it says so in `seen`, and how far it has moved by itself.
struct IdvCharacterEntry {
    device const packed_float4 *now, *before;
    uint matched;
    float tolerance;
    uint first, vertices; // The smallest index, and how many positions there are from it on.
};
struct IdvCharacterPicture {
    float4 now[4], before[4]; // Eye, forward, right, up.
    float4 move[3];           // From the last frame's (W, X, Y, 1) to W, X and Y of this one's camera.
    float2 size;
    float metre, valid;
};
struct IdvCharacterPoint {
    float4 position [[position]];
    float3 before; // The same spot of the character in the last frame, seen from this frame's camera: X, Y, W.
    float jump;    // In metres, 100 without a last frame.
    float outside; // 0 where all three corners have a position.
    uint id [[flat]];
};

vertex IdvCharacterPoint idv_character_point(uint v [[vertex_id]], uint i [[base_instance]], constant IdvCharacterPicture &f [[buffer(0)]],
                                             device const IdvCharacterEntry *entries [[buffer(1)]]) {
    device const IdvCharacterEntry &e = entries[i];
    IdvCharacterPoint out;
    out.id = i;
    // The index comes from a buffer of the game, which may hold something else by now.
    const uint place = v - e.first;
    out.outside = place >= e.vertices;
    out.position = out.outside > 0 ? float4(0, 0, 0, 1) : float4(e.now[place]);
    out.before = out.position.xyw;
    out.jump = 100;
    if (e.matched && f.valid > 0 && out.outside == 0) {
        const float4 a = out.position, b = float4(e.before[place]), from(b.w, b.x, b.y, 1);
        out.before = float3(dot(f.move[1], from), dot(f.move[2], from), dot(f.move[0], from));
        const float3 here = f.now[0].xyz + f.now[1].xyz*a.w + f.now[2].xyz*a.x + f.now[3].xyz*a.y;
        const float3 there = f.before[0].xyz + f.before[1].xyz*b.w + f.before[2].xyz*b.x + f.before[3].xyz*b.y;
        out.jump = distance(here, there)/f.metre;
    }
    return out;
}

inline bool idvCharacterShown(IdvCharacterPoint in, depth2d<float, access::read> depth, device const IdvCharacterEntry *entries) {
    if (in.outside > 0) return false;
    return abs(in.position.z - depth.read(uint2(in.position.xy))) <= entries[in.id].tolerance;
}

// By its bits, because the compiler may take for granted that there is no other number.
inline bool idvFinite(float x) { return (as_type<uint>(x) & 0x7f800000) != 0x7f800000; }

inline float2 idvCharacterMotion(IdvCharacterPoint in, constant IdvCharacterPicture &f) {
    // Nothing runs a metre in one frame: that is another character, or one that was put somewhere else.
    if (!idvFinite(in.jump) || in.jump > 1 || in.before.z <= 0) return 0;
    const float2 motion = in.position.xy - (in.before.xy/in.before.z*float2(.5f, -.5f) + .5f)*f.size;
    return idvFinite(motion.x) && idvFinite(motion.y) ? motion : 0;
}

fragment void idv_character_seen(IdvCharacterPoint in [[stage_in]], depth2d<float, access::read> depth [[texture(0)]],
                                 device const IdvCharacterEntry *entries [[buffer(1)]], device atomic_uint *seen [[buffer(2)]]) {
    if (idvCharacterShown(in, depth, entries)) atomic_store_explicit(seen + in.id, 1, memory_order_relaxed);
}

fragment float2 idv_character_motion(IdvCharacterPoint in [[stage_in]], depth2d<float, access::read> depth [[texture(0)]],
                                     constant IdvCharacterPicture &f [[buffer(0)]], device const IdvCharacterEntry *entries [[buffer(1)]],
                                     device atomic_uint *seen [[buffer(2)]]) {
    const bool shown = idvCharacterShown(in, depth, entries);
    if (shown) atomic_store_explicit(seen + in.id, 1, memory_order_relaxed);
    const float2 motion = idvCharacterMotion(in, f);
    if (!shown) discard_fragment();
    return motion;
}

struct IdvCharacterMarks { float2 motion [[color(0)]]; uint id [[color(1)]]; };
fragment IdvCharacterMarks idv_character_marks(IdvCharacterPoint in [[stage_in]], depth2d<float, access::read> depth [[texture(0)]],
                                               constant IdvCharacterPicture &f [[buffer(0)]], device const IdvCharacterEntry *entries [[buffer(1)]],
                                               device atomic_uint *seen [[buffer(2)]]) {
    const bool shown = idvCharacterShown(in, depth, entries);
    if (shown) atomic_store_explicit(seen + in.id, 1, memory_order_relaxed);
    const IdvCharacterMarks out{idvCharacterMotion(in, f), in.id+1};
    if (!shown) discard_fragment();
    return out;
}

// Paints what was found into the picture, for tests and for a look at a new game: DXMT_IDV_SCENE_SHOW. 1: characters are
// white, the rest is black. 2: their motion in 12 bits for each direction, 1/32 pixel around 2048. 3: a tint.
fragment float4 idv_character_show(present_data in [[stage_in]], texture2d<float, access::read> motion [[texture(0)]],
                                   texture2d<uint, access::read> ids [[texture(1)]], constant uint4 &how [[buffer(0)]]) {
    const uint2 p = min(uint2(in.uv*float2(how.yz)), how.yz-1);
    const uint id = ids.read(p).x;
    if (how.x == 1) return float4(float3(id != 0), 1);
    if (how.x == 3) {
        if (!id) discard_fragment();
        return float4(fract(float3(id)*float3(.61f, .37f, .83f)), .5f);
    }
    const uint2 v = uint2(clamp(motion.read(p).xy*32 + 2048.5f, 0.f, 4095.f));
    return float4(v.x >> 4, (v.x & 15) << 4 | v.y >> 8, v.y & 255, 255)/255;
}
