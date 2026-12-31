// The shaders of rays.cpp. Each one is the common part and its own, compiled when ray tracing is first used.
#pragma once
static const char *const rays_common = R"(#version 460
#extension GL_EXT_ray_query : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_buffer_reference2 : require
layout(local_size_x = 8, local_size_y = 8) in;
const int NONE = 0, FIXED = 1, LIT = 2, SHINING = 3;        // fixed: its light is in a texture; lit: by the lights, it can move; shining: always as bright

struct Light { vec3 at; float size; vec3 colour; float u0; vec3 attenuation; float u1; };
layout(set = 0, binding = 0, scalar) uniform Frame {
    vec4 camera[3], before[3];      // rows: from the camera to the world; from the world to the camera of the last picture
    vec2 lens, lens_before;
    vec3 fog_colour; float fog_begin;
    float fog_end; vec3 ambient;
    ivec2 size, light_size;         // of the view and of the pictures of light, in pixels
    ivec2 corner; int divide, lights;
    int shadows, mirrors, around, rays;
    int shadow_rays, number, fresh;
    Light light[16];
} f;
layout(set = 0, binding = 1) uniform accelerationStructureEXT world;
struct Vertex { vec3 at; uint normal; vec2 uv, light_uv; uint colour; };
layout(buffer_reference, scalar) readonly buffer Vertices { Vertex v[]; };
layout(buffer_reference, scalar) readonly buffer Indices { uvec3 i[]; };
struct Thing { Vertices vertices; Indices indices; vec4 before[3]; vec3 ambient, emission; int picture, light, mirror, kind; };
layout(set = 0, binding = 2, scalar) readonly buffer Things { Thing things[]; };
layout(set = 0, binding = 3) uniform sampler2D pictures[PICTURES];
layout(set = 0, binding = 4) uniform samplerCube cubes[CUBES];
layout(set = 0, binding = 5) uniform sampler2D drawn;                      // as the graphics card drew it
layout(set = 0, binding = 6, rgba32f) uniform image2D seen;                // normal in two halves of one number, distance, kind, how much it mirrors
layout(set = 0, binding = 7, rgba32f) uniform readonly image2D seen_before;
layout(set = 0, binding = 8, rgba8) uniform image2D colour;                // of the surface, without light; alpha: which mirrored picture
layout(set = 0, binding = 9, rg32f) uniform image2D moved;                 // where it was in the last picture, 0 to 1
layout(set = 0, binding = 10, rgba16f) uniform image2D around;             // light that comes back; alpha: how open the place is
layout(set = 0, binding = 11, rgba16f) uniform readonly image2D around_before;
layout(set = 0, binding = 12, rg16f) uniform image2D shade;                // what is left of the light; how many pictures are in the mean
layout(set = 0, binding = 13, rg16f) uniform readonly image2D shade_before;
layout(set = 0, binding = 14, rgba16f) uniform image2D around_a;
layout(set = 0, binding = 15, rg16f) uniform image2D shade_a;
layout(set = 0, binding = 16, rgba16f) uniform image2D around_b;
layout(set = 0, binding = 17, rg16f) uniform image2D shade_b;
layout(set = 0, binding = 18, rgba8) uniform writeonly image2D finished;
layout(push_constant) uniform Step { int step_size, step_from; };

vec2 oct(vec3 n) { n /= abs(n.x) + abs(n.y) + abs(n.z); return n.z >= 0 ? n.xy : (1 - abs(n.yx)) * vec2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1); }
vec3 unoct(vec2 p) { vec3 n = vec3(p, 1 - abs(p.x) - abs(p.y)); if (n.z < 0) n.xy = (1 - abs(n.yx)) * vec2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1); return normalize(n); }
float pack_normal(vec3 n) { return uintBitsToFloat(packUnorm2x16(oct(n) * 0.49 + 0.5)); }       // never a NaN: 0.99 at most
vec3 unpack_normal(float p) { return unoct((unpackUnorm2x16(floatBitsToUint(p)) - 0.5) / 0.49); }
float luminance(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }

vec3 eye() { return vec3(f.camera[0].w, f.camera[1].w, f.camera[2].w); }
vec3 through(vec2 place) {              // 0 to 1, from the top left. As long as 1 along the direction of the camera
    const vec3 way = vec3((place.x * 2 - 1) * f.lens.x, (1 - place.y * 2) * f.lens.y, -1);
    return vec3(dot(f.camera[0].xyz, way), dot(f.camera[1].xyz, way), dot(f.camera[2].xyz, way));
}
float pixel_at(float far) { return far * f.lens.y * 2 / float(f.size.y); }
float clear_of_fog(float far) { return f.fog_end > f.fog_begin ? clamp((f.fog_end - far) / (f.fog_end - f.fog_begin), 0, 1) : 1; }

struct Hit { float far; int kind; bool behind; vec3 normal, colour, light; vec3 own; int thing; float mirror; int mirror_picture; };
Vertex[3] corners(Thing t, int triangle) { const uvec3 i = t.indices.i[triangle]; return Vertex[3](t.vertices.v[i.x], t.vertices.v[i.y], t.vertices.v[i.z]); }
bool hole(rayQueryEXT q) {
    Thing t = things[rayQueryGetIntersectionInstanceCustomIndexEXT(q, false)];
    if (t.picture < 0) return false;
    const Vertex v[3] = corners(t, rayQueryGetIntersectionPrimitiveIndexEXT(q, false));
    const vec2 b = rayQueryGetIntersectionBarycentricsEXT(q, false);
    return textureLod(pictures[nonuniformEXT(t.picture)], v[0].uv * (1 - b.x - b.y) + v[1].uv * b.x + v[2].uv * b.y, 0).a < 0.5;
}
#define GO(q) while (rayQueryProceedEXT(q)) if (!hole(q)) rayQueryConfirmIntersectionEXT(q)
bool blocked(vec3 from, vec3 way, float distance, uint mask, uint flags) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, world, flags | gl_RayFlagsTerminateOnFirstHitEXT, mask, from, 0.005, way, distance);
    GO(q);
    return rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}
// The light of the game on something that can move: from the lights, with nothing between
vec3 lights_on(vec3 place, vec3 normal) {
    vec3 sum = vec3(0);
    for (int i = 0; i < f.lights; i++) {
        const vec3 l = f.light[i].at - place;
        const float d = length(l);
        sum += f.light[i].colour * max(dot(normal, l / d), 0) / max(dot(f.light[i].attenuation, vec3(1, d, d * d)), 0.01);
    }
    return sum;
}
Hit look(vec3 from, float nearest, vec3 way, float distance, uint mask, uint flags, float spread, float spread_more) {     // spread: how large what is seen gets with the distance
    rayQueryEXT q;
    rayQueryInitializeEXT(q, world, flags, mask, from, nearest, way, distance);
    GO(q);
    Hit h;
    h.far = distance; h.kind = NONE; h.behind = false; h.normal = -way; h.colour = h.light = h.own = vec3(0); h.thing = -1; h.mirror = 0; h.mirror_picture = -1;
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return h;
    h.far = rayQueryGetIntersectionTEXT(q, true);
    h.thing = rayQueryGetIntersectionInstanceCustomIndexEXT(q, true);
    Thing t = things[h.thing];
    h.kind = t.kind;
    const Vertex v[3] = corners(t, rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
    const vec2 b = rayQueryGetIntersectionBarycentricsEXT(q, true);
    const vec3 w = vec3(1 - b.x - b.y, b.x, b.y);
    h.own = v[0].at * w.x + v[1].at * w.y + v[2].at * w.z;
    const mat3 turn = mat3(rayQueryGetIntersectionObjectToWorldEXT(q, true));
    const vec3 a = turn * (v[1].at - v[0].at), c = turn * (v[2].at - v[0].at), flat_ = cross(a, c);
    vec3 n = turn * (unpackSnorm4x8(v[0].normal).xyz * w.x + unpackSnorm4x8(v[1].normal).xyz * w.y + unpackSnorm4x8(v[2].normal).xyz * w.z);
    if (dot(n, n) < 1e-6) n = flat_;
    n = normalize(n);
    h.behind = dot(flat_, way) > 0;
    if (dot(n, way) > 0) n = normalize(n - way * dot(n, way) * 1.02 / dot(way, way));      // the smooth normal may look away at an edge
    h.normal = n;
    vec4 surface = vec4(1);
    if (t.picture >= 0) {
        const vec2 uv = v[0].uv * w.x + v[1].uv * w.y + v[2].uv * w.z, ua = v[1].uv - v[0].uv, uc = v[2].uv - v[0].uv, pixels = vec2(textureSize(pictures[nonuniformEXT(t.picture)], 0));
        const float density = sqrt(abs(ua.x * uc.y - ua.y * uc.x) * pixels.x * pixels.y / max(length(flat_), 1e-8));
        surface = textureLod(pictures[nonuniformEXT(t.picture)], uv, log2(max((h.far * spread + spread_more) * density, 1e-3)));
    }
    h.colour = surface.rgb;
    if (t.mirror >= 0) { h.mirror = 1 - surface.a; h.mirror_picture = t.mirror; }
    h.light = t.emission + t.ambient;
    if (t.light >= 0) h.light += textureLod(pictures[nonuniformEXT(t.light)], v[0].light_uv * w.x + v[1].light_uv * w.y + v[2].light_uv * w.z, 0).rgb;
    if (h.kind == LIT) h.light += lights_on(from + way * h.far, n);
    h.light = clamp(h.light, 0, 1);
    return h;
}
vec2 chance(ivec2 pixel, int i) {       // two numbers, spread evenly over pixels, rays and pictures
    const vec2 p = vec2(pixel) + 5.588238 * float(f.number & 63);
    const float a = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))), b = fract(52.9829189 * fract(dot(p.yx + 47.3, vec2(0.06711056, 0.00583715))));
    return fract(vec2(a, b) + float(i) * vec2(0.7548776662, 0.5698402910));
}
mat3 around_axis(vec3 n) { const vec3 side = normalize(cross(abs(n.z) < 0.9 ? vec3(0, 0, 1) : vec3(1, 0, 0), n)); return mat3(side, cross(n, side), n); }
)";

// What each pixel shows
static const char *const rays_see = R"(
void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(p, f.size))) return;
    const vec3 way = through((vec2(p) + 0.5) / vec2(f.size));
    const Hit h = look(eye(), 0.05, way, 5000, 0xff, gl_RayFlagsCullBackFacingTrianglesEXT, pixel_at(1), 0);
    imageStore(seen, p, vec4(pack_normal(h.normal), h.far, float(h.kind), h.mirror));
    imageStore(colour, p, vec4(h.colour, float(h.mirror_picture + 1) / 255));
    vec2 was = vec2(-1);
    if (h.kind != NONE) {
        Thing t = things[h.thing];
        const vec4 own = vec4(h.own, 1), place = vec4(dot(t.before[0], own), dot(t.before[1], own), dot(t.before[2], own), 1);
        const vec3 c = vec3(dot(f.before[0], place), dot(f.before[1], place), dot(f.before[2], place));
        if (c.z < -0.05) was = vec2(c.x / -c.z / f.lens_before.x, -c.y / -c.z / f.lens_before.y) * 0.5 + 0.5;
        if (abs(imageLoad(seen_before, ivec2(was * vec2(f.size))).y + c.z) > 0.03 * -c.z + 0.05) was = vec2(-1);       // something else was there
    }
    imageStore(moved, p, vec4(was, 0, 0));
}
)";

// The light at each pixel, or at one of four
static const char *const rays_light_shader = R"(
void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(p, f.light_size))) return;
    const ivec2 q = min(p * f.divide, f.size - 1);
    const vec4 s = imageLoad(seen, q);
    const int kind = int(s.z);
    vec4 found = vec4(0, 0, 0, 1);
    float left = 1;
    if (kind == FIXED || kind == LIT) {
        const vec3 way = through((vec2(q) + 0.5) / vec2(f.size)), normal = unpack_normal(s.x), place = eye() + way * s.y + normal * (0.01 + s.y * 0.0015);
        if (f.around != 0) {
            const mat3 up = around_axis(normal);
            found = vec4(0);
            for (int i = 0; i < f.rays; i++) {
                const vec2 r = chance(p, i);
                const float a = r.x * 6.2831853, e = sqrt(r.y);
                const vec3 d = up * vec3(cos(a) * e, sin(a) * e, sqrt(1 - r.y));
                const Hit h = look(place, 0.005, d, 7, 0xff, gl_RayFlagsNoneEXT, 0.15, 0);
                if (h.kind == NONE) { found.a += 1; continue; }
                if (!h.behind) found.rgb += h.colour * h.light * (h.kind == SHINING ? 1.6 : 1.0) * (1 - h.far / 7);
                found.a += h.kind == SHINING ? 1 : smoothstep(0, 1.6, h.far);
            }
            found /= float(f.rays);
        }
        if (f.shadows != 0 && f.lights > 0) {
            float share[16], total = 0;
            for (int i = 0; i < f.lights; i++) {
                const vec3 l = f.light[i].at - place;
                const float d = length(l);
                total += share[i] = luminance(f.light[i].colour) * max(dot(normal, l / d), 0) / max(dot(f.light[i].attenuation, vec3(1, d, d * d)), 0.01);
            }
            if (total > 0.02) {
                float open = 0;
                for (int n = 0; n < f.shadow_rays; n++) {
                    const vec2 r = chance(p.yx + 13, n);
                    float at = chance(p + 29, n).x * total; int i = 0;
                    while (i < f.lights - 1 && at > share[i]) at -= share[i++];
                    const float a = r.x * 6.2831853;
                    const vec3 l = f.light[i].at - place, side = around_axis(normalize(l)) * vec3(vec2(cos(a), sin(a)) * sqrt(r.y) * f.light[i].size, 0);
                    const vec3 d = l + side; const float far = length(d);
                    // On what has its light in a texture only the shadows of what can move are missing
                    // The lights of the game for what moves often stand behind walls: there the shadow is weaker, but the feet stay on the ground
                    if (kind == FIXED) open += !blocked(place, d / far, min(far, 60), 2, gl_RayFlagsNoneEXT) ? 1 : blocked(place, d / far, min(far, 60), 1, gl_RayFlagsNoneEXT) ? 0.25 : 0;
                    else open += blocked(place, d / far, min(far, 12), 3, gl_RayFlagsNoneEXT) ? 0 : 1;
                }
                const float own = max(luminance(f.ambient), 0.25) + (kind == LIT ? total * 0.35 : 0);      // the lights of the game stand anywhere: never all of it
                left = (own + total * open / float(f.shadow_rays)) / (own + total);
            }
        }
    }
    // The mean with the pictures before
    float count = 1;
    const vec2 was = imageLoad(moved, q).xy;
    if (f.fresh == 0 && was.x >= 0 && was.y >= 0 && was.x < 1 && was.y < 1) {
        const vec2 at = was * vec2(f.light_size) - 0.5; const ivec2 base = ivec2(floor(at)); const vec2 part = at - vec2(base);
        vec4 a = vec4(0); vec2 b = vec2(0); float sum = 0;
        for (int i = 0; i < 4; i++) {
            const ivec2 o = base + ivec2(i & 1, i >> 1);
            if (any(lessThan(o, ivec2(0))) || any(greaterThanEqual(o, f.light_size))) continue;
            const vec4 t = imageLoad(seen_before, min(o * f.divide, f.size - 1));
            if (int(t.z) != kind || dot(unpack_normal(t.x), unpack_normal(s.x)) < 0.8) continue;
            const float w = ((i & 1) == 1 ? part.x : 1 - part.x) * ((i >> 1) == 1 ? part.y : 1 - part.y);
            a += imageLoad(around_before, o) * w; b += imageLoad(shade_before, o).xy * w; sum += w;
        }
        if (sum > 0.1) {
            count = min(b.y / sum * 32, 23) + 1;
            found = mix(a / sum, found, 1 / count);
            left = mix(b.x / sum, left, 1 / min(count, 6));
        }
    }
    imageStore(around, p, found);
    imageStore(shade, p, vec4(left, count / 32, 0, 0));
}
)";

// Takes the noise away: a mean with the pixels nearby that are of the same surface
static const char *const rays_smooth = R"(
vec4 read_around(ivec2 p) { return step_from == 0 ? imageLoad(around, p) : step_from == 1 ? imageLoad(around_a, p) : imageLoad(around_b, p); }
vec2 read_shade(ivec2 p) { return step_from == 0 ? imageLoad(shade, p).xy : step_from == 1 ? imageLoad(shade_a, p).xy : imageLoad(shade_b, p).xy; }
void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(p, f.light_size))) return;
    const vec4 s = imageLoad(seen, min(p * f.divide, f.size - 1));
    vec4 a = read_around(p); vec2 b = read_shade(p);
    const float here = b.x;
    if (s.z == float(FIXED) || s.z == float(LIT)) {
        const vec3 normal = unpack_normal(s.x);
        const float tight = mix(3, 14, clamp(b.y * 32 / 12, 0, 1));      // shadows keep their edges once the mean is good
        float sum = 1, sum_b = 1;
        for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
            const ivec2 o = p + ivec2(x, y) * step_size;
            if ((x == 0 && y == 0) || any(lessThan(o, ivec2(0))) || any(greaterThanEqual(o, f.light_size))) continue;
            const vec4 t = imageLoad(seen, min(o * f.divide, f.size - 1));
            if (t.z != s.z) continue;
            const float w = exp(-float(x * x + y * y) * 0.3) * pow(max(dot(normal, unpack_normal(t.x)), 0), 24) * exp(-abs(t.y - s.y) / (s.y * 0.015 * float(step_size) + 0.02));
            const vec2 c = read_shade(o);
            const float v = w * exp(-abs(c.x - here) * tight);
            a += read_around(o) * w; sum += w;
            b.x += c.x * v; sum_b += v;
        }
        a /= sum; b.x /= sum_b;
    }
    if (step_from == 1) { imageStore(around_b, p, a); imageStore(shade_b, p, vec4(b, 0, 0)); }
    else { imageStore(around_a, p, a); imageStore(shade_a, p, vec4(b, 0, 0)); }
}
)";

// Puts the light and the reflections in the picture
static const char *const rays_finish = R"(
float turn_to(ivec2 p, ivec2 step_, vec4 s, vec3 normal) {     // how much the normal changes in one pixel, on the side of the same surface
    float least = 0.5;
    for (int i = -1; i <= 1; i += 2) {
        const vec4 t = imageLoad(seen, clamp(p + step_ * i, ivec2(0), f.size - 1));
        if (t.z == s.z && abs(t.y - s.y) < s.y * 0.02 + 0.02) least = min(least, distance(unpack_normal(t.x), normal));
    }
    return least;
}
void main() {
    const ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(p, f.size))) return;
    vec3 c = texelFetch(drawn, p + f.corner, 0).rgb;
    const vec4 s = imageLoad(seen, p);
    const int kind = int(s.z);
    if (kind == FIXED || kind == LIT) {
        const vec3 normal = unpack_normal(s.x);
        vec4 a = vec4(0); float left = 0;
        if (f.divide == 1) { a = imageLoad(around_a, p); left = imageLoad(shade_a, p).x; }
        else {
            const vec2 at = vec2(p) / float(f.divide); const ivec2 base = ivec2(at); const vec2 part = at - vec2(base);
            float sum = 0;
            for (int i = 0; i < 4; i++) {
                const ivec2 o = min(base + ivec2(i & 1, i >> 1), f.light_size - 1);
                const vec4 t = imageLoad(seen, min(o * f.divide, f.size - 1));
                const float w = ((i & 1) == 1 ? part.x : 1 - part.x) * ((i >> 1) == 1 ? part.y : 1 - part.y) * (t.z == s.z ? 1 : 0.001) * exp(-abs(t.y - s.y) / (s.y * 0.02 + 0.02)) * pow(max(dot(normal, unpack_normal(t.x)), 0), 8) + 1e-6;
                a += imageLoad(around_a, o) * w; left += imageLoad(shade_a, o).x * w; sum += w;
            }
            a /= sum; left /= sum;
        }
        const vec4 surface = imageLoad(colour, p);
        const float clear = clear_of_fog(s.y);
        const vec3 way = normalize(through((vec2(p) + 0.5) / vec2(f.size)));
        vec3 more = vec3(0);
        // What the game took from its picture of the surroundings, where they are mirrored, does not get darker, and gives way to the real thing
        vec3 mirrored = vec3(0);
        const int cube = int(surface.a * 255 + 0.5) - 1;
        if (cube >= 0 && s.w > 0.01) {
            const vec3 to = reflect(way, normal);
            mirrored = texture(cubes[nonuniformEXT(cube)], to).rgb * s.w;
            if (f.mirrors != 0) {
                const vec3 place = eye() + through((vec2(p) + 0.5) / vec2(f.size)) * s.y + normal * (0.01 + s.y * 0.0015);
                // On a round thing the pixels nearby look in other directions: each one sees that much more of the pictures
                const float bend = max(turn_to(p, ivec2(1, 0), s, normal), turn_to(p, ivec2(0, 1), s, normal));
                const Hit h = look(place, 0.005, to, 200, 0xff, gl_RayFlagsNoneEXT, pixel_at(1) + 0.012 + 2 * bend, pixel_at(s.y));
                if (h.kind != NONE && !h.behind) {
                    // Lamps and shining clothes were painted for the picture of the game: they keep the most of it
                    const float keep = max(kind == LIT ? 0.8 : 0.5, smoothstep(0.4, 0.75, luminance(c)));
                    more += max(mix(f.fog_colour, h.colour * h.light, clear_of_fog(s.y + h.far)) * s.w, mirrored * keep) - mirrored;
                }
            }
        }
        const vec3 lit = max(c - f.fog_colour * (1 - clear) - mirrored * clear, 0);
        if (f.around != 0) {
            more += surface.rgb * a.rgb * 0.45 * (1 - c);
            // The light in the textures has a part of this darkness, and what shines by itself has none
            left *= mix(1, a.a, (kind == FIXED ? 0.4 : 0.5) * (1 - smoothstep(0.35, 0.7, luminance(c))));
        }
        c += lit * (left - 1) + more * clear;
    }
    imageStore(finished, p, vec4(clamp(c, 0, 1), 1));
}
)";

static const char *const rays_put_vertex = "#version 450\nvoid main() { gl_Position = vec4(gl_VertexIndex == 1 ? 3 : -1, gl_VertexIndex == 2 ? 3 : -1, 0, 1); }\n";
static const char *const rays_put_fragment = "#version 450\nlayout(set = 0, binding = 0) uniform sampler2D s; layout(push_constant) uniform P { ivec2 corner; } p; layout(location = 0) out vec4 o;\n"
    "void main() { o = texelFetch(s, ivec2(gl_FragCoord.xy) - p.corner, 0); }\n";
