// The shaders of shade.cpp
#pragma once
// ---- The scene again: from the camera, with what the picture does not tell; and from the lights
static const char *const shade_scene_vertex = R"(#version 450
layout(push_constant) uniform P { vec4 rows[3]; vec2 lens; float kind, holes; } p;      // from its own space to the camera
layout(location = 0) in vec3 at; layout(location = 1) in vec4 normal; layout(location = 2) in vec2 uv;
layout(location = 0) out vec3 v_at; layout(location = 1) out vec3 v_normal; layout(location = 2) out vec2 v_uv;
void main() {
    v_at = vec3(dot(p.rows[0], vec4(at, 1)), dot(p.rows[1], vec4(at, 1)), dot(p.rows[2], vec4(at, 1)));
    v_normal = vec3(dot(p.rows[0].xyz, normal.xyz), dot(p.rows[1].xyz, normal.xyz), dot(p.rows[2].xyz, normal.xyz));
    v_uv = uv;
    gl_Position = vec4(v_at.xy / p.lens, 0.05, -v_at.z);        // 1 at the camera, 0 far away
}
)";
static const char *const shade_scene_fragment = R"(#version 450
layout(push_constant) uniform P { vec4 rows[3]; vec2 lens; float kind, holes; } p;
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(location = 0) in vec3 v_at; layout(location = 1) in vec3 v_normal; layout(location = 2) in vec2 v_uv;
layout(location = 0) out vec4 o_normal; layout(location = 1) out float o_far;
void main() {
    vec3 flat_ = cross(dFdx(v_at), dFdy(v_at));
    if (dot(flat_, v_at) > 0) flat_ = -flat_;
    if (p.holes > 0.5 && texture(picture, v_uv).a < 0.5) discard;
    vec3 n = dot(v_normal, v_normal) < 1e-8 ? flat_ : v_normal;
    o_normal = vec4(normalize(dot(n, n) < 1e-20 ? vec3(0, 0, 1) : n), p.kind);
    o_far = -v_at.z;
}
)";
static const char *const shade_map_vertex = R"(#version 450
layout(push_constant) uniform P { vec4 rows[3]; vec2 lens; float kind, holes; } p;      // from its own space to the map
layout(location = 0) in vec3 at; layout(location = 2) in vec2 uv;
layout(location = 0) out vec2 v_uv;
void main() { v_uv = uv; gl_Position = vec4(dot(p.rows[0], vec4(at, 1)), dot(p.rows[1], vec4(at, 1)), dot(p.rows[2], vec4(at, 1)), 1); }
)";
static const char *const shade_map_fragment = R"(#version 450
layout(push_constant) uniform P { vec4 rows[3]; vec2 lens; float kind, holes; } p;
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(location = 0) in vec2 v_uv;
void main() { if (p.holes > 0.5 && texture(picture, v_uv).a < 0.5) discard; }
)";

// ---- On the whole picture
static const char *const shade_full_vertex = "#version 450\nvoid main() { gl_Position = vec4(gl_VertexIndex == 1 ? 3 : -1, gl_VertexIndex == 2 ? 3 : -1, 0, 1); }\n";
static const char *const shade_common = R"(#version 450
struct Caster { vec4 rows[3]; vec3 light; float radius; vec2 corner; float strength, reach; };     // rows: from the camera to the map, in metres: across, up, away from the light
layout(set = 0, binding = 0, std140) uniform Frame {
    vec2 lens, size;                // of what is seen one metre away; in pixels
    vec3 fog_colour; float fog_begin;
    float fog_end, slot, soft, radius;          // slot: part of the pictures of the lights that each caster has; soft: how large the lights look
    ivec2 corner; int casters, divide;
    int looks, taps, slices, steps;
    Caster caster[16];
} f;
layout(set = 0, binding = 1) uniform sampler2D normals;     // alpha: the kind of thing
layout(set = 0, binding = 2) uniform sampler2D fars;
layout(set = 0, binding = 3) uniform sampler2D things;      // from the lights: what moves,
layout(set = 0, binding = 4) uniform sampler2D walls;       // and the first wall or floor behind it
layout(set = 0, binding = 5) uniform sampler2D found;       // how open the place is, what is left of the light
layout(set = 0, binding = 6) uniform sampler2D drawn;
const int NONE = 0, FIXED = 1, LIT = 2, SHINING = 3;
vec3 place_at(vec2 pixel, float far) { const vec2 s = pixel / f.size * 2 - 1; return vec3(s.x * f.lens.x, -s.y * f.lens.y, -1) * far; }
bool lit_kind(float k) { const int n = int(k + 0.5); return n == FIXED || n == LIT; }
)";
static const char *const shade_look = R"(
layout(location = 0) out vec2 o;
const float PI = 3.14159265;
float bayer(ivec2 p) { const int t[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5); return (float(t[(p.y & 3) * 4 + (p.x & 3)]) + 0.5) / 16; }

// How much of the sky over the surface is free: in some directions, the highest thing on both sides
float open_at(vec3 place, vec3 normal, vec2 pixel, float turn, float move) {
    const vec3 eye = normalize(-place);
    const float radius = min(f.radius * f.size.y / (2 * f.lens.y * -place.z), f.size.y * 0.25);       // in pixels
    if (radius < 1.5) return 1;
    const float reach = radius * 2 * f.lens.y * -place.z / f.size.y;
    float sum = 0;
    for (int i = 0; i < f.slices; i++) {
        const float a = (float(i) + turn) * PI / float(f.slices);
        const vec3 way = vec3(cos(a), sin(a), 0), across = way - dot(way, eye) * eye, axis = normalize(cross(way, eye));
        const vec3 flat_ = normal - axis * dot(normal, axis);
        const float size = max(length(flat_), 1e-4), c = clamp(dot(flat_, eye) / size, -1, 1), n = sign(dot(across, flat_)) * acos(c);
        const float low[2] = float[2](cos(n + PI / 2), cos(n - PI / 2));
        float high[2] = low;
        for (int s = 0; s < f.steps; s++) {
            const float k = (float(s) + move) / float(f.steps), far = max(k * k * radius, 1.0 + float(s));
            for (int side = 0; side < 2; side++) {
                const vec2 at = floor(pixel + vec2(way.x, -way.y) * (side == 0 ? far : -far)) + 0.5;
                if (any(lessThan(at, vec2(0))) || any(greaterThanEqual(at, f.size))) continue;
                const float there = texelFetch(fars, ivec2(at), 0).r;
                if (there <= 0) continue;
                const vec3 d = place_at(at, there) - place;
                const float l = max(length(d), 1e-4);
                high[side] = max(high[side], mix(low[side], dot(d / l, eye), clamp(2 - 2 * l / reach, 0, 1)));      // what is near the end counts less and less
            }
        }
        const float h0 = -acos(clamp(high[1], -1, 1)), h1 = acos(clamp(high[0], -1, 1));
        sum += size * (c + 2 * h0 * sin(n) - cos(2 * h0 - n) + c + 2 * h1 * sin(n) - cos(2 * h1 - n)) / 4;
    }
    return clamp(sum / float(f.slices), 0, 1);
}
// The light that things in the way leave
float left_at(vec3 place, vec3 normal, int kind, float turn) {
    float left = 1;
    const float pixel = -place.z * 2 * f.lens.y / f.size.y;
    for (int i = 0; i < f.casters; i++) {
        const Caster c = f.caster[i];
        const float toward = dot(normal, c.light);
        const vec3 from = place + normal * (0.012 + pixel * 0.7) + c.light * 0.01;
        const vec3 m = vec3(dot(c.rows[0], vec4(from, 1)), dot(c.rows[1], vec4(from, 1)), dot(c.rows[2], vec4(from, 1)));
        if (m.z < -c.radius || m.z > c.reach || any(greaterThan(abs(m.xy), vec2(c.radius)))) continue;
        // Behind a wall or under the floor there is none
        const vec2 at = m.xy / c.radius * 0.5 + 0.5;
        const float edge = 1.5 / (f.slot * float(textureSize(things, 0).x));
        float seen = 0;
        for (int k = 0; k < 4; k++) {
            const vec2 o = clamp(at + vec2(k & 1, k >> 1) * 0.012 - 0.006, edge, 1 - edge);
            seen += m.z < textureLod(walls, c.corner + o * f.slot, 0).r * c.reach + 0.1 ? 0.25 : 0;
        }
        if (seen == 0) continue;
        const float slope = min(sqrt(max(1 - toward * toward, 0)) / max(toward, 0.15), 4), here = (m.z + c.radius) / (2 * c.radius);
        // Where there is nothing the map has 1, and this place may be farther than that
        #define DARK(z, bias) ((z) < 0.9999 && (z) < here - (bias) / (2 * c.radius))
        // What is in the way, and how far from here: the farther, the softer
        float sum = 0, count = 0;
        const float wide = clamp((m.z + c.radius) * f.soft, 0.02, 0.35) / c.radius * 0.5;
        for (int k = 0; k < f.looks; k++) {
            const float r = sqrt((float(k) + 0.5) / float(f.looks)), a = float(k) * 2.39996323 + turn * 2 * PI;
            const vec2 o = at + vec2(cos(a), sin(a)) * r * wide;
            if (any(lessThan(o, vec2(edge))) || any(greaterThan(o, vec2(1 - edge)))) continue;
            const float z = textureLod(things, c.corner + o * f.slot, 0).r;
            if (DARK(z, 0.012 + slope * r * wide * c.radius * 0.8)) { sum += z; count++; }
        }
        if (count == 0) continue;
        const float soft = clamp((here - sum / count) * 2 * c.radius * f.soft, 0.008, 0.35) / c.radius * 0.5;
        float dark = 0;
        for (int k = 0; k < f.taps; k++) {
            const float r = sqrt((float(k) + 0.5) / float(f.taps)), a = float(k) * 2.39996323 + turn * 2 * PI;
            const vec2 o = at + vec2(cos(a), sin(a)) * r * soft;
            if (any(lessThan(o, vec2(edge))) || any(greaterThan(o, vec2(1 - edge)))) continue;
            const float z = textureLod(things, c.corner + o * f.slot, 0).r;
            dark += DARK(z, 0.01 + slope * r * soft * c.radius * 1.2) ? 1 : 0;
        }
        const float faces = smoothstep(0.02, 0.3, toward), near = 1 - smoothstep(c.reach * 0.5, c.reach, m.z);
        left = min(left, 1 - dark / float(f.taps) * seen * faces * near * c.strength * (kind == LIT ? 0.7 : 1));
    }
    return left;
}
void main() {
    const ivec2 p = ivec2(gl_FragCoord.xy), q = min(p * f.divide, ivec2(f.size) - 1);
    const vec4 n = texelFetch(normals, q, 0);
    o = vec2(1);
    if (!lit_kind(n.w)) return;
    const vec3 place = place_at(vec2(q) + 0.5, texelFetch(fars, q, 0).r), normal = normalize(n.xyz);
    const float a = bayer(p), b = bayer(p.yx + ivec2(1, 2));
    if (f.slices > 0) o.x = open_at(place + normal * 0.004 * -place.z * 0.5, normal, vec2(q) + 0.5, a, b);
    if (f.casters > 0) o.y = left_at(place, normal, int(n.w + 0.5), a);
}
)";
// The noise repeats every four pixels: the mean of 16 of the same surface has none
static const char *const shade_smooth = R"(
layout(location = 0) out vec2 o;
void main() {
    const ivec2 p = ivec2(gl_FragCoord.xy), last = ivec2(f.size) - 1, end = textureSize(found, 0) - 1;
    const ivec2 q = min(p * f.divide, last);
    const vec4 n = texelFetch(normals, q, 0);
    o = texelFetch(found, p, 0).rg;
    if (!lit_kind(n.w)) return;
    const vec3 place = place_at(vec2(q) + 0.5, texelFetch(fars, q, 0).r);
    const float pixel = -place.z * 2 * f.lens.y / f.size.y * float(f.divide);
    vec2 sum = vec2(0); float all = 0;
    for (int y = -2; y < 2; y++) for (int x = -2; x < 2; x++) {
        const ivec2 r = clamp(p + ivec2(x, y), ivec2(0), end), s = min(r * f.divide, last);
        const vec4 m = texelFetch(normals, s, 0);
        if (abs(m.w - n.w) > 0.5) continue;
        const float off = abs(dot(place_at(vec2(s) + 0.5, texelFetch(fars, s, 0).r) - place, n.xyz));       // from the plane of this surface
        const float w = pow(max(dot(n.xyz, m.xyz), 0), 8) * exp(-off / (0.01 + pixel * 1.5)) + 1e-5;
        sum += texelFetch(found, r, 0).rg * w; all += w;
    }
    if (all > 0) o = sum / all;
}
)";
// What the picture is multiplied by
static const char *const shade_put = R"(
layout(location = 0) out vec4 o;
void main() {
    const ivec2 p = ivec2(gl_FragCoord.xy) - f.corner;
    const vec4 n = texelFetch(normals, clamp(p, ivec2(0), ivec2(f.size) - 1), 0);
#ifndef SHOW
    if (!lit_kind(n.w)) discard;
#endif
    const float far = texelFetch(fars, p, 0).r;
    vec2 left;
    if (f.divide == 1) left = texelFetch(found, p, 0).rg;
    else {
        const vec2 at = vec2(p) / float(f.divide); const ivec2 base = ivec2(at); const vec2 part = at - vec2(base);
        float all = 0; left = vec2(0);
        for (int i = 0; i < 4; i++) {
            const ivec2 r = min(base + ivec2(i & 1, i >> 1), textureSize(found, 0) - 1), s = min(r * f.divide, ivec2(f.size) - 1);
            const vec4 m = texelFetch(normals, s, 0);
            const float w = ((i & 1) == 1 ? part.x : 1 - part.x) * ((i >> 1) == 1 ? part.y : 1 - part.y) * (abs(m.w - n.w) < 0.5 ? 1 : 0.001) * exp(-abs(texelFetch(fars, s, 0).r - far) / (far * 0.02 + 0.02)) * pow(max(dot(n.xyz, m.xyz), 0), 8) + 1e-6;
            left += texelFetch(found, r, 0).rg * w; all += w;
        }
        left /= all;
    }
    const vec3 c = texelFetch(drawn, p + f.corner, 0).rgb;
    const float clear = f.fog_end > f.fog_begin ? clamp((f.fog_end - far) / (f.fog_end - f.fog_begin), 0, 1) : 1;
    // Lamps and screens painted on the walls keep their light, and so does the fog
    const float most = max(c.r, max(c.g, c.b));
    const float open = mix(1, left.x * left.x * (3 - 2 * left.x) * 0.35 + left.x * 0.65, 0.9 * (1 - smoothstep(0.7, 1, most)));
    const float rest = open * mix(1, left.y, 1 - 0.6 * smoothstep(0.92, 1, most));
    const vec3 lit = max(c - f.fog_colour * (1 - clear), 0) / max(c, 1e-3);
    o = vec4(1 - lit * (1 - rest), 1);
#ifdef SHOW
    const vec2 z = (vec2(p) + 0.5) / f.size;
    if (z.x < 0.5 && z.y < 0.5) o = vec4(vec3(pow(textureLod(things, z * 2, 0).r, 2) * 0.6), 1);
    else if (z.y < 0.5) o = vec4(vec3(textureLod(walls, z * 2 - vec2(1, 0), 0).r), 1);
    else { const vec2 y = z * 2 - vec2(z.x < 0.5 ? 0 : 1, 1); const vec4 g = texelFetch(normals, ivec2(y * f.size), 0); o = z.x < 0.5 ? vec4(int(g.w + 0.5) == LIT, int(g.w + 0.5) == FIXED, int(g.w + 0.5) == SHINING, 1) : vec4(texelFetch(found, ivec2(y * f.size), 0).ggg, 1); }
#endif
}
)";
