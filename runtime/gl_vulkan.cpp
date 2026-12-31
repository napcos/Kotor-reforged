// The renderer of this project: the OpenGL 1.x that the game uses, drawn with Vulkan. The state is kept here;
// for each draw it becomes a pair of shaders (shaders.cpp), a pipeline and the data they read.
#ifndef KOTOR_NO_VULKAN
#include "display.hpp"
#include "rays.hpp"
#include "shaders.hpp"
#include "vulkan.hpp"
#include "window.hpp"
#define GL_GLEXT_PROTOTYPES
#include <SDL.h>
#include <SDL_opengl.h>
#include <SDL_vulkan.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

static std::recursive_mutex gl_lock;        // the card has one queue, and the game more than one thread
#define TURN std::lock_guard<std::recursive_mutex> turn(gl_lock)

// ---- Matrices, by column as in OpenGL
struct Matrix { float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; };
static Matrix operator*(const Matrix &a, const Matrix &b) {
    Matrix r;
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) r.m[c * 4 + i] = a.m[i] * b.m[c * 4] + a.m[4 + i] * b.m[c * 4 + 1] + a.m[8 + i] * b.m[c * 4 + 2] + a.m[12 + i] * b.m[c * 4 + 3];
    return r;
}
static void rows(float *to, const Matrix &a) { for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) to[r * 4 + c] = a.m[c * 4 + r]; }
static bool plain(const Matrix &a) { static const Matrix one; return !std::memcmp(a.m, one.m, sizeof one.m); }

// ---- Textures. What the game gives stays in memory, because it comes a level at a time and in parts.
struct Texture {
    struct Level { u32 width = 0, height = 0; VkFormat format = VK_FORMAT_UNDEFINED; std::vector<u8> data; bool opaque = false, changed = false, given = false; };     // given: by the program, not copied from the screen
    Level level[6][15];
    int base = 3;       // what the parts of a colour mean, a Base
    bool cube = false, make_levels = false, changed = false;
    u32 min = 0x2702, mag = 0x2601, wrap_s = 0x2901, wrap_t = 0x2901, wrap_r = 0x2901, anisotropy = 1;
    Image image; bool opaque = false;
    VkSampler sampler = nullptr, sampler_flat = nullptr;
    u32 times = 1;      // how much larger the image is than what the game gave: only for letters
    int holes = -1;     // whether parts of it are not there, by its alpha; -1: not looked at yet
    float scale_x = 1, scale_y = 1;     // the same for a copy of the screen, which has more pixels than the game believes
    ~Texture() { image_drop(image); }
};
static std::map<u32, std::shared_ptr<Texture>> textures;
static std::shared_ptr<Texture> texture_zero[2];
static u32 next_texture = 1;

// flat: for a part of the interface that shows its texture once. Made larger, it would take colour from the opposite side
static VkSampler sampler(const Texture &t, bool flat) {
    static std::map<std::vector<u32>, VkSampler> made;
    const bool letters = t.times > 1;
    VkSampler &s = made[{t.min, t.mag, t.wrap_s, t.wrap_t, t.wrap_r, t.anisotropy, flat, letters}];
    if (s) return s;
    auto wrap = [](u32 w) {
        return w == 0x8370 ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : w == 0x2901 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : w == 0x812d ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    };
    VkSamplerCreateInfo c{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    c.magFilter = t.mag == 0x2600 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    c.minFilter = t.min == 0x2600 || t.min == 0x2700 || t.min == 0x2702 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    c.mipmapMode = t.min >= 0x2702 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    c.addressModeU = wrap(t.wrap_s); c.addressModeV = wrap(t.wrap_t); c.addressModeW = wrap(t.wrap_r);
    c.maxLod = t.min < 0x2700 ? 0.25f : VK_LOD_CLAMP_NONE;
    if (flat) c.addressModeU = c.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (letters) { c.magFilter = c.minFilter = VK_FILTER_LINEAR; c.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR; c.maxLod = VK_LOD_CLAMP_NONE; }
    c.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (t.anisotropy > 1 && gpu.features.samplerAnisotropy && c.minFilter == VK_FILTER_LINEAR) { c.anisotropyEnable = VK_TRUE; c.maxAnisotropy = std::min(float(t.anisotropy), gpu.properties.limits.maxSamplerAnisotropy); }
    check(vkCreateSampler(gpu.device, &c, nullptr, &s), "vkCreateSampler");
    return s;
}

static u32 face_of(u32 target) { return target >= 0x8515 && target < 0x851b ? target - 0x8515 : 0; }
static u32 block_bytes(VkFormat f) { return f == VK_FORMAT_BC1_RGB_UNORM_BLOCK || f == VK_FORMAT_BC1_RGBA_UNORM_BLOCK ? 8 : 16; }
static u32 level_bytes(const Texture::Level &l) { return l.format == VK_FORMAT_R8G8B8A8_UNORM ? l.width * l.height * 4 : (l.width + 3) / 4 * ((l.height + 3) / 4) * block_bytes(l.format); }

// ---- Letters. The game draws them pixel for pixel, with no filter: that is how they are known. When the picture is larger than
// the game believes, their texture is made larger too, and then its edges are made sharp again.
static std::vector<u8> pixels_of(const Texture::Level &l) {
    if (l.format == VK_FORMAT_R8G8B8A8_UNORM) return l.data;
    std::vector<u8> out(size_t(l.width) * l.height * 4);
    const u32 bytes = block_bytes(l.format);
    const u8 *b = l.data.data();
    for (u32 y = 0; y < l.height; y += 4) for (u32 x = 0; x < l.width; x += 4, b += bytes) {
        const u8 *c = b + bytes - 8;
        const u32 one = c[0] | c[1] << 8, two = c[2] | c[3] << 8;
        int color[4][3], alpha[8];
        const u32 both[2] = {one, two};
        for (int i = 0; i < 2; i++) { color[i][0] = int(both[i] >> 11) * 255 / 31; color[i][1] = int(both[i] >> 5 & 63) * 255 / 63; color[i][2] = int(both[i] & 31) * 255 / 31; }
        for (int i = 0; i < 3; i++) { color[2][i] = (2 * color[0][i] + color[1][i]) / 3; color[3][i] = (color[0][i] + 2 * color[1][i]) / 3; }
        alpha[0] = b[0]; alpha[1] = b[1];
        for (int i = 2; i < 8; i++) alpha[i] = b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7 : i < 6 ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5 : i == 6 ? 0 : 255;
        u64 places = 0;
        for (int i = 0; i < 6; i++) places |= u64(b[2 + i]) << 8 * i;
        for (u32 i = 0; i < 16; i++) {
            if (x + i % 4 >= l.width || y + i / 4 >= l.height) continue;
            u8 *p = &out[((y + i / 4) * size_t(l.width) + x + i % 4) * 4];
            const int *from = color[c[4 + i / 4] >> i % 4 * 2 & 3];
            for (int n = 0; n < 3; n++) p[n] = u8(from[n]);
            p[3] = l.format == VK_FORMAT_BC2_UNORM_BLOCK ? u8((b[i / 2] >> i % 2 * 4 & 15) * 17) : u8(alpha[places >> 3 * i & 7]);
        }
    }
    return out;
}
static bool letters(const Texture &t) {
    const Texture::Level &l = t.level[0][0];
    return t.mag == 0x2600 && t.min == 0x2600 && !t.cube && l.width >= 128 && l.width <= 1024 && l.height <= 1024 && !l.opaque && l.given && !l.data.empty()
        && (l.format == VK_FORMAT_R8G8B8A8_UNORM || l.format == VK_FORMAT_BC2_UNORM_BLOCK || l.format == VK_FORMAT_BC3_UNORM_BLOCK)
        && picture_sizes()[picture_size()].height > display().game_height;
}
static Texture::Level enlarge(const Texture::Level &l, u32 times) {
    const std::vector<u8> from = pixels_of(l);
    const int w = int(l.width), h = int(l.height), k = int(times);
    std::vector<float> weight(size_t(k) * 6);           // Lanczos, for each place between two pixels
    std::vector<int> start(size_t(k), 0);
    for (int i = 0; i < k; i++) {
        const float at = (float(i) + 0.5f) / float(k) - 0.5f, low = std::floor(at);
        float sum = 0;
        start[i] = int(low) - 2;
        for (int n = 0; n < 6; n++) {
            const float d = (at - low - float(n - 2)) * 3.14159265f;
            sum += weight[i * 6 + n] = std::abs(d) < 1e-4f ? 1 : std::abs(d) >= 9.42f ? 0 : 3 * std::sin(d) * std::sin(d / 3) / (d * d);
        }
        for (int n = 0; n < 6; n++) weight[i * 6 + n] /= sum;
    }
    // Colour counts only where there is a letter, or the edges would take the colour of nothing. It goes along in the same way
    std::vector<float> in(size_t(w) * h * 4), across(size_t(w) * k * h * 4);
    for (size_t i = 0; i < in.size(); i += 4) { const float a = float(from[i + 3]) / 255; for (int c = 0; c < 3; c++) in[i + c] = float(from[i + c]) * a; in[i + 3] = a; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w * k; x++) for (int n = 0; n < 6; n++) {
        const float *p = &in[(size_t(y) * w + std::clamp(x / k + start[x % k] + n, 0, w - 1)) * 4], f = weight[x % k * 6 + n];
        for (int c = 0; c < 4; c++) across[(size_t(y) * w * k + x) * 4 + c] += p[c] * f;
    }
    Texture::Level big;
    big.width = l.width * times; big.height = l.height * times; big.format = VK_FORMAT_R8G8B8A8_UNORM; big.changed = true;
    big.data.resize(size_t(big.width) * big.height * 4);
    for (int y = 0; y < h * k; y++) for (int x = 0; x < w * k; x++) {
        float sum[4] = {};
        for (int n = 0; n < 6; n++) {
            const float *p = &across[(size_t(std::clamp(y / k + start[y % k] + n, 0, h - 1)) * w * k + x) * 4], f = weight[y % k * 6 + n];
            for (int c = 0; c < 4; c++) sum[c] += p[c] * f;
        }
        u8 *p = &big.data[(size_t(y) * w * k + x) * 4];
        const float a = sum[3];
        for (int c = 0; c < 3; c++) p[c] = a > 0.02f ? u8(std::clamp(sum[c] / a, 0.f, 255.f)) : 255;
        p[3] = u8(std::clamp((a - 0.5f) * 2.2f + 0.5f, 0.f, 1.f) * 255 + 0.5f);
    }
    return big;
}

// Sends what changed to the card. False when the texture has nothing to show
static bool prepare(Texture &t) {
    if (!t.level[0][0].width) return false;
    const u32 faces = t.cube ? 6 : 1;
    if (!t.changed && t.image.image) return true;
    t.holes = -1;
    Texture::Level big;
    const u32 times = letters(t) ? 4 : 1;
    if (times > 1) big = enlarge(t.level[0][0], times);
    if (times != t.times) { t.times = times; t.sampler = t.sampler_flat = nullptr; }
    const bool copy = t.scale_x != 1 || t.scale_y != 1;
    if (copy) { big.width = u32(float(t.level[0][0].width) * t.scale_x + 0.5f); big.height = u32(float(t.level[0][0].height) * t.scale_y + 0.5f); big.format = t.level[0][0].format; big.opaque = t.level[0][0].opaque; }
    const Texture::Level &base = times > 1 || copy ? big : t.level[0][0];
    u32 full = 1, levels = 1;
    while ((std::max(base.width, base.height) >> full) > 0) full++;
    const bool made = (t.make_levels || times > 1) && !copy && base.format == VK_FORMAT_R8G8B8A8_UNORM;
    if (made) levels = full;
    else while (!copy && levels < full && levels < 15) {
        bool there = true;
        for (u32 f = 0; f < faces; f++) { const auto &l = t.level[f][levels]; there &= l.width == std::max(base.width >> levels, 1u) && l.height == std::max(base.height >> levels, 1u) && l.format == base.format; }
        if (!there) break;
        levels++;
    }
    for (u32 f = 1; f < faces; f++) if (t.level[f][0].width != base.width || t.level[f][0].format != base.format) return false;
    bool fresh = !t.image.image || t.image.width != base.width || t.image.height != base.height || t.image.levels != levels || t.image.format != base.format || t.opaque != base.opaque;
    relieve();
    if (fresh) {
        image_drop(t.image);
        t.image = image_create(base.width, base.height, levels, t.cube, base.format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, base.opaque);
        t.opaque = base.opaque;
    }
    VkCommandBuffer c = commands();
    barrier(c, t.image, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (copy && fresh) {
        const VkClearColorValue none = {{0, 0, 0, 0}};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(c, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &none, 1, &all);
        barrier(c, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    }
    if (!copy) for (u32 f = 0; f < faces; f++) for (u32 n = 0; n < (made ? 1 : levels); n++) {
        Texture::Level &l = times > 1 ? big : t.level[f][n];
        if ((!l.changed && !fresh) || l.data.empty()) continue;
        Slice s = stream(u32(l.data.size()), 16);
        c = commands();
        std::memcpy(s.p, l.data.data(), l.data.size());
        VkBufferImageCopy r{s.offset, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, n, f, 1}, {0, 0, 0}, {l.width, l.height, 1}};
        vkCmdCopyBufferToImage(c, s.buffer, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        l.changed = false;
    }
    if (made) for (u32 n = 1; n < levels; n++) {
        barrier(c, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, n - 1, 1);
        VkImageBlit b{};
        b.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, n - 1, 0, faces}; b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, n, 0, faces};
        b.srcOffsets[1] = {i32(std::max(base.width >> (n - 1), 1u)), i32(std::max(base.height >> (n - 1), 1u)), 1};
        b.dstOffsets[1] = {i32(std::max(base.width >> n, 1u)), i32(std::max(base.height >> n, 1u)), 1};
        vkCmdBlitImage(c, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
    }
    if (made && levels > 1) {
        barrier(c, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, levels - 1);
        barrier(c, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, levels - 1, 1);
    } else barrier(c, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    t.changed = false;
    return true;
}

// ---- State
struct Enables {
    bool lighting = false, light[LIGHTS] = {}, fog = false, blend = false, alpha = false, depth = false, stencil = false, two_side = false, cull = false, normalize = false,
        color_material = false, secondary = false, vertex_program = false, fragment_shader = false, d1[UNITS] = {}, d2[UNITS] = {}, cube[UNITS] = {}, generate[UNITS][4] = {};
};
struct ColorState { u32 source = 1, destination = 0, alpha_func = 0x207; float alpha_ref = 0; bool mask[4] = {true, true, true, true}; float clear[4] = {}; };
struct FogState { u32 mode = 0x800, coordinate = 0x8452; float density = 1, start = 0, end = 1, color[4] = {}; };
struct DepthState { u32 func = 0x201; bool write = true; float clear = 1; };
struct StencilFace { u32 func = 0x207, fail = 0x1e00, zfail = 0x1e00, pass = 0x1e00, ref = 0, mask = ~0u, write = ~0u; };
struct StencilState { StencilFace face[2]; u32 active = 0, clear = 0; };
struct PolygonState { u32 cull = 0x405, front = 0x901, mode = 0x1b02; };
struct Light { float ambient[4] = {0, 0, 0, 1}, diffuse[4] = {0, 0, 0, 1}, specular[4] = {0, 0, 0, 1}, position[4] = {0, 0, 1, 0}, attenuation[4] = {1, 0, 0, 0}; };
struct LightState {
    Light light[LIGHTS];
    float model[4] = {0.2f, 0.2f, 0.2f, 1}, ambient[4] = {0.2f, 0.2f, 0.2f, 1}, diffuse[4] = {0.8f, 0.8f, 0.8f, 1}, specular[4] = {0, 0, 0, 1}, emission[4] = {0, 0, 0, 1}, shininess = 0;
    u32 color_material = 0x1602;
    LightState() { for (float &v : light[0].diffuse) v = 1; for (float &v : light[0].specular) v = 1; }
};
struct TextureUnit {
    std::shared_ptr<Texture> d1, d2, cube;      // d1, of one dimension, is made as a picture with one row
    u32 mode = 0x2100, rgb = 0x2100, alpha = 0x2100, source_rgb[3] = {0x1702, 0x8578, 0x8576}, source_alpha[3] = {0x1702, 0x8578, 0x8576},
        operand_rgb[3] = {0x300, 0x300, 0x302}, operand_alpha[3] = {0x302, 0x302, 0x302}, scale_rgb = 1, scale_alpha = 1, generate[4] = {0x2400, 0x2400, 0x2400, 0x2400};
};
struct State {      // what glPushAttrib keeps
    Enables on; ColorState color; FogState fog; DepthState depth; StencilState stencil; PolygonState polygon; LightState light;
    i32 viewport[4] = {}; float line = 1, point = 1; u32 matrix_mode = 0x1700, unit = 0;
};
struct Array { bool on = false, normalized = false; u32 size = 4, type = 0x1406, stride = 0, pointer = 0, buffer = 0; };
struct Program { std::string text; bool changed = true, good = false; u32 module = 0, attributes = 0; float local[96][4] = {}; };
struct Ati { AtiShader shader; u32 serial = 0; };
struct Vertex { float v[7][4]; };           // position, normal, colour, four coordinates

struct Pbuffer { Target target; ~Pbuffer() { target_free(target); } };       // a picture without a window, that can become a texture

struct Context {
    State s;
    std::vector<std::pair<u32, State>> saved;
    TextureUnit unit[UNITS];
    std::vector<Matrix> modelview{Matrix()}, projection{Matrix()}, texture[UNITS];
    float current[SLOTS][4];
    Array array[SLOTS];
    u32 client_unit = 0, buffer = 0, elements = 0;
    std::shared_ptr<Program> program;
    std::shared_ptr<Ati> ati;
    u32 mode = 0; std::vector<Vertex> vertices;
    SDL_Window *window = nullptr;
    std::shared_ptr<Pbuffer> pbuffer;       // what it draws on, instead of the window
    bool changed = true;                    // the uniforms
    u32 error = 0;
    Context() {
        for (auto &m : texture) m.emplace_back();
        for (auto &c : current) { c[0] = c[1] = c[2] = 0; c[3] = 1; }
        for (float &v : current[COLOR]) v = 1;
        current[NORMAL][2] = 1;
        for (auto &u : unit) { u.d1 = u.d2 = texture_zero[0]; u.cube = texture_zero[1]; }
    }
};
static std::vector<std::unique_ptr<Context>> contexts;
static thread_local Context *now;
static thread_local u32 now_id, now_dc;
static float environment[96][4];            // shared, as the game sets them once and has one context that draws
static bool environment_changed = true;
static float ati_constant[8][4];
static std::map<u32, std::shared_ptr<Program>> programs;
static std::map<u32, std::shared_ptr<Ati>> ati_shaders;
static std::map<u32, std::pair<u32, u32>> buffers;      // address in the program's memory, size
static u32 next_name = 1, ati_serial = 0;
static u32 unpack_align = 4, unpack_row = 0, unpack_skip_rows = 0, unpack_skip_pixels = 0, pack_align = 4;
static int swap_interval = 1;

// ---- Shader modules and pipelines
struct Module { VkShaderModule module; u32 attributes; bool good; };
static std::vector<Module> modules{{}};
static u32 module_of(const std::string &glsl, bool vertex, u32 attributes) {
    std::vector<u32> code = compile(glsl, vertex);
    Module m{nullptr, attributes, !code.empty()};
    if (m.good) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, code.size() * 4, code.data()};
        check(vkCreateShaderModule(gpu.device, &c, nullptr, &m.module), "vkCreateShaderModule");
    } else note("a shader could not be made: what uses it is not drawn");
    modules.push_back(m);
    return u32(modules.size() - 1);
}
template <class K> struct ByBytes {
    size_t operator()(const K &k) const { u64 h = 0xcbf29ce484222325; for (size_t i = 0; i < sizeof k; i++) h = (h ^ reinterpret_cast<const u8 *>(&k)[i]) * 0x100000001b3; return size_t(h); }
    bool operator()(const K &a, const K &b) const { return !std::memcmp(&a, &b, sizeof a); }
};
template <class K, class V> using Cache = std::unordered_map<K, V, ByBytes<K>, ByBytes<K>>;

struct PipelineKey {
    u32 vertex, fragment;
    u8 topology, line_mode, cull, clockwise, blend, source, destination, mask;
    u8 depth, depth_write, depth_func, stencil, samples, pad[3];
    u8 stencil_ops[2][4];                   // fail, pass, depth fail, func
    struct { u8 format, pad; u16 stride; } slot[SLOTS];
};
static VkDescriptorSetLayout set_layout;
static VkPipelineLayout layout;
static VkPipelineCache pipeline_cache;

static VkBlendFactor blend_factor(u32 f) {
    switch (f) {
    case 0: return VK_BLEND_FACTOR_ZERO;
    case 0x300: return VK_BLEND_FACTOR_SRC_COLOR; case 0x301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x302: return VK_BLEND_FACTOR_SRC_ALPHA; case 0x303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x304: return VK_BLEND_FACTOR_DST_ALPHA; case 0x305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x306: return VK_BLEND_FACTOR_DST_COLOR; case 0x307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x308: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    default: return VK_BLEND_FACTOR_ONE;
    }
}
static VkStencilOp stencil_op(u32 o) {
    switch (o) {
    case 0: return VK_STENCIL_OP_ZERO; case 0x1e01: return VK_STENCIL_OP_REPLACE; case 0x1e02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP; case 0x1e03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case 0x150a: return VK_STENCIL_OP_INVERT; case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP; case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default: return VK_STENCIL_OP_KEEP;
    }
}
static VkPipeline pipeline(const PipelineKey &k) {
    static Cache<PipelineKey, VkPipeline> made;
    static PipelineKey last; static VkPipeline last_made;
    if (last_made && !std::memcmp(&k, &last, sizeof k)) return last_made;
    VkPipeline &p = made[k];
    if (!p) {
        VkPipelineShaderStageCreateInfo stages[2] = {};
        for (int i = 0; i < 2; i++) { stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
            stages[i].module = modules[i ? k.fragment : k.vertex].module; stages[i].pName = "main"; }
        VkVertexInputBindingDescription bindings[SLOTS]; VkVertexInputAttributeDescription attributes[SLOTS];
        u32 n = 0;
        for (u32 i = 0; i < SLOTS; i++) if (k.slot[i].format) { bindings[n] = {i, k.slot[i].stride, VK_VERTEX_INPUT_RATE_VERTEX}; attributes[n++] = {i, i, VkFormat(k.slot[i].format), 0}; }
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, n, bindings, n, attributes};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VkPrimitiveTopology(k.topology), VK_FALSE};
        VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = k.line_mode && gpu.features.fillModeNonSolid ? VkPolygonMode(k.line_mode) : VK_POLYGON_MODE_FILL;
        raster.cullMode = k.cull; raster.frontFace = k.clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE; raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VkSampleCountFlagBits(k.samples);
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = k.depth; depth.depthWriteEnable = k.depth_write; depth.depthCompareOp = VkCompareOp(k.depth_func); depth.stencilTestEnable = k.stencil;
        depth.front = {VkStencilOp(k.stencil_ops[0][0]), VkStencilOp(k.stencil_ops[0][1]), VkStencilOp(k.stencil_ops[0][2]), VkCompareOp(k.stencil_ops[0][3]), 0, 0, 0};
        depth.back = {VkStencilOp(k.stencil_ops[1][0]), VkStencilOp(k.stencil_ops[1][1]), VkStencilOp(k.stencil_ops[1][2]), VkCompareOp(k.stencil_ops[1][3]), 0, 0, 0};
        VkPipelineColorBlendAttachmentState blend{k.blend, VkBlendFactor(k.source), VkBlendFactor(k.destination), VK_BLEND_OP_ADD, VkBlendFactor(k.source), VkBlendFactor(k.destination), VK_BLEND_OP_ADD, k.mask};
        VkPipelineColorBlendStateCreateInfo colors{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &blend, {}};
        VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_LINE_WIDTH, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
        VkPipelineDynamicStateCreateInfo dynamics{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 6, dynamic};
        VkGraphicsPipelineCreateInfo c{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        c.stageCount = 2; c.pStages = stages; c.pVertexInputState = &input; c.pInputAssemblyState = &assembly; c.pViewportState = &view; c.pRasterizationState = &raster;
        c.pMultisampleState = &samples; c.pDepthStencilState = &depth; c.pColorBlendState = &colors; c.pDynamicState = &dynamics; c.layout = layout; c.renderPass = pass_of(k.samples);
        check(vkCreateGraphicsPipelines(gpu.device, pipeline_cache, 1, &c, nullptr, &p), "vkCreateGraphicsPipelines");
        if (made.size() % 25 == 0) note("%zu pipelines, %zu shaders", made.size(), modules.size() - 1);
    }
    last = k; last_made = p;
    return p;
}

static Texture *missing[2];     // black, for a texture that is not there
static void renderer_start(SDL_Window *w) {
    static bool started;
    if (started) return;
    started = true;
    gpu_start(w);
    VkDescriptorSetLayoutBinding b[2 + UNITS];
    for (u32 i = 0; i < 2 + UNITS; i++) b[i] = {i, i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
        VkShaderStageFlags(i == 0 ? VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT : i == 1 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT), nullptr};
    VkDescriptorSetLayoutCreateInfo s{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2 + UNITS, b};
    check(vkCreateDescriptorSetLayout(gpu.device, &s, nullptr, &set_layout), "vkCreateDescriptorSetLayout");
    VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &set_layout, 0, nullptr};
    check(vkCreatePipelineLayout(gpu.device, &l, nullptr, &layout), "vkCreatePipelineLayout");
    VkPipelineCacheCreateInfo p{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    check(vkCreatePipelineCache(gpu.device, &p, nullptr, &pipeline_cache), "vkCreatePipelineCache");
    for (int i = 0; i < 2; i++) {
        texture_zero[i] = std::make_shared<Texture>(); texture_zero[i]->cube = i;
        Texture *t = missing[i] = new Texture;
        t->cube = i; t->min = t->mag = 0x2600; t->changed = true;
        for (int f = 0; f < (i ? 6 : 1); f++) { auto &x = t->level[f][0]; x.width = x.height = 1; x.format = VK_FORMAT_R8G8B8A8_UNORM; x.data = {0, 0, 0, 255}; x.changed = true; }
    }
}

// ---- Drawing
static void fill_uniforms(const Context &x, Uniforms &u) {
    const Matrix &mv = x.modelview.back();
    rows(u.modelview, mv);
    rows(u.mvp, x.projection.back() * mv);
    const float *m = mv.m;      // the inverse of the upper part, turned: normals
    float a = m[5] * m[10] - m[6] * m[9], b = m[6] * m[8] - m[4] * m[10], c = m[4] * m[9] - m[5] * m[8], d = m[0] * a + m[1] * b + m[2] * c;
    d = d ? 1 / d : 1;
    const float n[9] = {a * d, b * d, c * d, (m[2] * m[9] - m[1] * m[10]) * d, (m[0] * m[10] - m[2] * m[8]) * d, (m[1] * m[8] - m[0] * m[9]) * d,
        (m[1] * m[6] - m[2] * m[5]) * d, (m[2] * m[4] - m[0] * m[6]) * d, (m[0] * m[5] - m[1] * m[4]) * d};
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) u.normal[i * 4 + j] = n[i * 3 + j]; u.normal[i * 4 + 3] = 0; }
    for (int i = 0; i < UNITS; i++) rows(u.texture[i], x.texture[i].back());
    const LightState &l = x.s.light;
    for (int i = 0; i < LIGHTS; i++) {
        std::memcpy(u.position[i], l.light[i].position, 16); std::memcpy(u.ambient[i], l.light[i].ambient, 16); std::memcpy(u.diffuse[i], l.light[i].diffuse, 16);
        std::memcpy(u.specular[i], l.light[i].specular, 16); std::memcpy(u.attenuation[i], l.light[i].attenuation, 16);
    }
    std::memcpy(u.material_ambient, l.ambient, 16); std::memcpy(u.material_diffuse, l.diffuse, 16); std::memcpy(u.material_specular, l.specular, 16);
    std::memcpy(u.emission, l.emission, 16); std::memcpy(u.scene, l.model, 16);
    const FogState &f = x.s.fog;
    std::memcpy(u.fog_color, f.color, 16);
    u.fog[0] = f.density; u.fog[1] = f.start; u.fog[2] = f.end; u.fog[3] = f.end != f.start ? 1 / (f.end - f.start) : 1;
    u.misc[0] = x.s.color.alpha_ref; u.misc[1] = l.shininess; u.misc[2] = x.s.point; u.misc[3] = 0;
    std::memset(u.environment, 0, sizeof u.environment);
    std::memcpy(u.constant, ati_constant, sizeof u.constant);
    if (x.s.on.fragment_shader && x.ati) for (int i = 0; i < 8; i++) if (x.ati->shader.constant_set[i]) std::memcpy(u.constant[i], x.ati->shader.constant[i], 16);
}
static u32 vertex_shader(Context &x) {
    if (x.s.on.vertex_program && x.program) {
        Program &p = *x.program;
        if (p.changed) {
            ProgramText t = vertex_program(p.text);
            if (!t.error.empty()) note("vertex program: %s\n%s", t.error.c_str(), p.text.c_str());
            p.module = t.error.empty() ? module_of(t.glsl, true, t.attributes) : 0;
            p.changed = false;
        }
        return p.module;
    }
    static Cache<VertexKey, u32> made;
    VertexKey k{};
    const Enables &on = x.s.on;
    if ((k.lighting = on.lighting)) {
        for (int i = 0; i < LIGHTS; i++) if (on.light[i]) k.lights |= u8(1 << i);
        if (on.color_material) { u32 c = x.s.light.color_material; k.color_material = c == 0x1600 ? 1 : c == 0x1200 ? 2 : c == 0x1201 ? 3 : c == 0x1202 ? 4 : 5; }
    }
    k.normalize = on.normalize; k.fog_attribute = on.fog && x.s.fog.coordinate == 0x8451;
    for (int i = 0; i < UNITS; i++) if (on.d1[i] || on.d2[i] || on.cube[i] || (on.fragment_shader && x.ati)) {
        k.units |= u8(1 << i);
        if (!plain(x.texture[i].back())) k.matrices |= u8(1 << i);
        for (int c = 0; c < 4; c++) if (on.generate[i][c]) switch (x.unit[i].generate[c]) {
            case 0x2401: k.generate[i][c] = 1; break; case 0x2402: k.generate[i][c] = 3; break; case 0x8511: k.generate[i][c] = 4; break; case 0x8512: k.generate[i][c] = 5; break;
            default: k.generate[i][c] = 2;
        }
    }
    u32 &m = made[k];
    if (!m) { ProgramText t = vertex_fixed(k); m = module_of(t.glsl, true, t.attributes); }
    return m;
}
static u32 fragment_shader(Context &x, Texture **used) {
    static Cache<FragmentKey, u32> made;
    FragmentKey k;
    std::memset(&k, 0, sizeof k);
    const Enables &on = x.s.on;
    const Ati *ati = on.fragment_shader && x.ati && x.ati->serial ? x.ati.get() : nullptr;
    if (ati) {
        k.program = ati->serial;
        for (const AtiStep &s : ati->shader.steps) if (s.kind == AtiStep::SAMPLE) {
            u32 i = s.dst - 0x8921;
            if (i < UNITS) k.unit[i].target = on.cube[i] ? 0x8513 : 0xde1;
        }
    }
    for (int i = 0; i < UNITS; i++) {
        const TextureUnit &n = x.unit[i];
        FragmentKey::Unit &t = k.unit[i];
        if (!ati && (on.cube[i] || on.d2[i] || on.d1[i])) t.target = on.cube[i] ? 0x8513 : 0xde1;
        if (!t.target) continue;
        Texture *p = t.target == 0x8513 ? n.cube.get() : on.d1[i] && (ati || !on.d2[i]) ? n.d1.get() : n.d2.get();     // the game leaves the other one on, for its shaders
        if (!prepare(*p)) { if (!ati) { t.target = 0; continue; } p = missing[t.target == 0x8513]; prepare(*p); }
        used[i] = p;
        if (ati) continue;
        t.mode = u16(n.mode);
        if (n.mode == 0x8570) {
            t.rgb = u16(n.rgb); t.alpha = u16(n.alpha); t.scale_rgb = u16(n.scale_rgb); t.scale_alpha = u16(n.scale_alpha);
            for (int j = 0; j < 3; j++) { t.source_rgb[j] = u16(n.source_rgb[j]); t.source_alpha[j] = u16(n.source_alpha[j]); t.operand_rgb[j] = u16(n.operand_rgb[j]); t.operand_alpha[j] = u16(n.operand_alpha[j]); }
        }
    }
    if (on.alpha && x.s.color.alpha_func != 0x207) k.alpha_test = u16(x.s.color.alpha_func);
    if (on.fog) k.fog = u16(x.s.fog.mode);
    k.secondary = on.secondary && !ati;
    u32 &m = made[k];
    if (!m) m = module_of(fragment_text(k, ati ? &ati->shader : nullptr), false, 0);
    return m;
}

struct Input { VkFormat format = VK_FORMAT_UNDEFINED; u32 stride = 0; VkBuffer buffer = nullptr; VkDeviceSize offset = 0; };
struct Shaders { u32 vertex, fragment; Texture *used[UNITS]; bool flat = false; };
static struct Bound {           // what the command buffer has, to say it only once
    u32 frame = ~0u; Context *context = nullptr;
    Slice uniforms, environment; VkDescriptorSet set; VkPipeline pipeline; bool offsets;
    Texture *used[UNITS]; VkImageView views[UNITS]; VkSampler samplers[UNITS];
    float viewport[4]; const Target *target; float line; u32 stencil[2][3];
    const Program *program;
} bound;
static void seen_at(const Target &t, const i32 *view, float *v) {       // where a part of the screen is seen: larger in a menu
    const float x = float(t.game_width) / 2, y = float(t.game_height) / 2;
    v[0] = (float(view[0]) - x) * t.zoom + x; v[1] = (float(view[1]) - y) * t.zoom + y;
    v[2] = float(view[2]) * t.zoom; v[3] = float(view[3]) * t.zoom;
}

static Target *target_now(Context &x) {         // none when there is no window
    if (x.pbuffer) { return &x.pbuffer->target; }
    if (!x.window) return nullptr;
    static u32 frame = ~0u; static SDL_Window *window; static Target *target;      // the size of the window is looked at once for each frame
    if (frame != frame_number() || window != x.window) { target = target_of(x.window); commands(); frame = frame_number(); window = x.window; }
    return target;
}

static bool ready(Context &x, Shaders &h) {     // before the vertices are put in memory
    if (!target_now(x)) return false;
    relieve();
    prepare(*missing[0]);
    std::memset(h.used, 0, sizeof h.used);
    h.vertex = vertex_shader(x);
    if (!modules[h.vertex].good) return false;
    h.fragment = fragment_shader(x, h.used);
    return modules[h.fragment].good;
}
static void draw(Context &x, const Shaders &h, const Input *in, VkPrimitiveTopology topology, const Slice *index, VkIndexType index_type, u32 count, i32 first) {
    const State &s = x.s;
    Target *target = target_now(x);
    VkCommandBuffer c = drawing(*target);

    if (bound.frame != frame_number()) { bound = Bound(); bound.frame = frame_number(); bound.target = nullptr; bound.line = 0; std::memset(bound.stencil, 0xfe, sizeof bound.stencil); }
    bool changed_set = false;
    const u32 align = u32(std::max<VkDeviceSize>(gpu.properties.limits.minUniformBufferOffsetAlignment, 16));
    if (bound.context != &x || x.changed) {
        Slice n = stream(sizeof(Uniforms), align);
        fill_uniforms(x, *static_cast<Uniforms *>(n.p));
        changed_set |= n.buffer != bound.uniforms.buffer; bound.uniforms = n; bound.offsets = false; x.changed = false; bound.context = &x;
    }
    if (!bound.environment.buffer || (x.s.on.vertex_program && (environment_changed || bound.program != x.program.get()))) {
        Slice n = stream(192 * 16, align);
        std::memcpy(n.p, environment, sizeof environment);
        if (x.program) std::memcpy(static_cast<u8 *>(n.p) + sizeof environment, x.program->local, sizeof x.program->local);
        changed_set |= n.buffer != bound.environment.buffer; bound.environment = n; bound.offsets = false; environment_changed = false; bound.program = x.program.get();
    }
    VkImageView views[UNITS]; VkSampler samplers[UNITS];
    for (int i = 0; i < UNITS; i++) {
        Texture *t = h.used[i] ? h.used[i] : missing[0];
        VkSampler &a = h.flat && !i ? t->sampler_flat : t->sampler;
        if (!a) a = sampler(*t, h.flat && !i);
        views[i] = t->image.view; samplers[i] = a;
    }
    changed_set |= std::memcmp(views, bound.views, sizeof views) || std::memcmp(samplers, bound.samplers, sizeof samplers);
    if (changed_set) {
        std::memcpy(bound.views, views, sizeof views); std::memcpy(bound.samplers, samplers, sizeof samplers);
        bound.set = descriptor_set(set_layout);
        VkDescriptorBufferInfo b[2] = {{bound.uniforms.buffer, 0, sizeof(Uniforms)}, {bound.environment.buffer, 0, 192 * 16}};
        VkDescriptorImageInfo t[UNITS]; VkWriteDescriptorSet w[2 + UNITS];
        for (u32 i = 0; i < 2 + UNITS; i++) {
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, bound.set, i, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, nullptr, nullptr};
            if (i < 2) w[i].pBufferInfo = &b[i];
            else { t[i - 2] = {samplers[i - 2], views[i - 2], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}; w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &t[i - 2]; }
        }
        vkUpdateDescriptorSets(gpu.device, 2 + UNITS, w, 0, nullptr);
        bound.offsets = false;
    }
    if (!bound.offsets) {
        u32 offsets[2] = {bound.uniforms.offset, bound.environment.offset};
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &bound.set, 2, offsets);
        bound.offsets = true;
    }

    PipelineKey k;
    std::memset(&k, 0, sizeof k);
    k.samples = u8(target->samples); k.vertex = h.vertex; k.fragment = h.fragment; k.topology = u8(topology);
    k.line_mode = s.polygon.mode == 0x1b01 ? VK_POLYGON_MODE_LINE : s.polygon.mode == 0x1b00 ? VK_POLYGON_MODE_POINT : 0;
    if (s.on.cull) k.cull = s.polygon.cull == 0x404 ? VK_CULL_MODE_FRONT_BIT : s.polygon.cull == 0x408 ? VK_CULL_MODE_FRONT_AND_BACK : VK_CULL_MODE_BACK_BIT;
    k.clockwise = s.polygon.front == 0x900;
    if (s.on.blend) { k.blend = 1; k.source = u8(blend_factor(s.color.source)); k.destination = u8(blend_factor(s.color.destination)); }
    for (int i = 0; i < 4; i++) if (s.color.mask[i]) k.mask |= u8(1 << i);
    if (s.on.depth) { k.depth = 1; k.depth_write = s.depth.write; k.depth_func = s.depth.func & 7; }
    const StencilFace &front = s.stencil.face[0], &back = s.stencil.face[s.on.two_side ? 1 : 0];
    if (s.on.stencil) {
        k.stencil = 1;
        for (int i = 0; i < 2; i++) { const StencilFace &f = i ? back : front; k.stencil_ops[i][0] = u8(stencil_op(f.fail)); k.stencil_ops[i][1] = u8(stencil_op(f.pass)); k.stencil_ops[i][2] = u8(stencil_op(f.zfail)); k.stencil_ops[i][3] = f.func & 7; }
    }
    for (int i = 0; i < SLOTS; i++) if (in[i].buffer) { k.slot[i].format = u8(in[i].format); k.slot[i].stride = u16(in[i].stride); }
    VkPipeline p = pipeline(k);
    if (p != bound.pipeline) { vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p); bound.pipeline = p; }
    float v[4];
    seen_at(*target, s.viewport, v);
    if (bound.target != target || std::memcmp(bound.viewport, v, sizeof v)) {
        const float x = v[0] * target->scale_x, y = float(target->height) - v[1] * target->scale_y;
        const float w = std::max(v[2], 1.0f) * target->scale_x, high = std::max(v[3], 1.0f) * target->scale_y;
        VkViewport n{x, y, w, -high, 0, 1};
        vkCmdSetViewport(c, 0, 1, &n);
        const i32 x0 = std::clamp(i32(x + 0.5f), 0, i32(target->width)), x1 = std::clamp(i32(x + w + 0.5f), x0, i32(target->width));
        const i32 y0 = std::clamp(i32(y - high + 0.5f), 0, i32(target->height)), y1 = std::clamp(i32(y + 0.5f), y0, i32(target->height));
        VkRect2D r{{x0, y0}, {u32(x1 - x0), u32(y1 - y0)}};
        vkCmdSetScissor(c, 0, 1, &r);
        std::memcpy(bound.viewport, v, sizeof bound.viewport); bound.target = target;
    }
    if (const float line = gpu.features.wideLines ? std::clamp(s.line * target->scale_y, 1.0f, gpu.properties.limits.lineWidthRange[1]) : 1; bound.line != line) { vkCmdSetLineWidth(c, line); bound.line = line; }
    for (int i = 0; i < 2; i++) {
        const StencilFace &f = i ? back : front;
        VkStencilFaceFlags face = i ? VK_STENCIL_FACE_BACK_BIT : VK_STENCIL_FACE_FRONT_BIT;
        const u32 n[3] = {f.mask & 255, f.write & 255, f.ref & 255};
        if (!std::memcmp(n, bound.stencil[i], sizeof n)) continue;
        vkCmdSetStencilCompareMask(c, face, n[0]); vkCmdSetStencilWriteMask(c, face, n[1]); vkCmdSetStencilReference(c, face, n[2]);
        std::memcpy(bound.stencil[i], n, sizeof n);
    }
    for (u32 i = 0; i < SLOTS; i++) if (in[i].buffer) vkCmdBindVertexBuffers(c, i, 1, &in[i].buffer, &in[i].offset);
    if (index) { vkCmdBindIndexBuffer(c, index->buffer, index->offset, index_type); vkCmdDrawIndexed(c, count, 1, 0, first, 0); }
    else vkCmdDraw(c, count, 1, u32(first), 0);
}
// The same value for all the vertices
static Input constant_input(const Context &x, int slot) {
    Slice s = stream(16, 16);
    std::memcpy(s.p, x.current[slot], 16);
    return {VK_FORMAT_R32G32B32A32_SFLOAT, 0, s.buffer, s.offset};
}
// Vulkan has no quads or loops, and not all cards have fans: a list of triangles or lines instead
static VkPrimitiveTopology topology(u32 mode, u32 count, const u32 *in, std::vector<u32> *out) {
    auto at = [&](u32 i) { return in ? in[i] : i; };
    switch (mode) {
    case 0: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case 1: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case 2: for (u32 i = 0; i < count; i++) out->push_back(at(i)); if (count) out->push_back(at(0)); return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case 3: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case 4: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case 5: case 8: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case 7: for (u32 i = 0; i + 3 < count; i += 4) for (u32 j : {0, 1, 2, 0, 2, 3}) out->push_back(at(i + j)); return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    default: for (u32 i = 2; i < count; i++) for (u32 j : {0u, i - 1, i}) out->push_back(at(j)); return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}

// ---- Ray tracing (rays.cpp). What the solid part of the scene is made of goes there too; when that part is complete, the rays do
// their work. The game draws in this order: what does not move, shadows, what moves, what is transparent, the interface
static RayView scene_view;
static bool main_view(const Context &x, const Target &t) {
    const Matrix &p = x.projection.back();
    return !x.pbuffer && p.m[11] == -1 && p.m[0] > 0 && p.m[5] > 0 && x.s.viewport[2] >= i32(t.game_width) - 2 && x.s.viewport[3] * 2 > i32(t.game_height) && x.modelview.size() > 1 && t.zoom == 1;
}
static bool rays_begun;                     // in this picture
// The soft shadows of the game: it keeps a copy of the picture, draws the shadows alone, copies and blurs them, and puts all together.
// That happens before characters and doors are drawn, so the rays have to wait
static bool soft_shadows_now;
static void scene_done(Context &x) {
    if (soft_shadows_now) return;
    if (!rays_waiting() || !x.window || x.pbuffer) return;
    scene_draw(*target_of(x.window), scene_view);
    rays_begun = true;
    bound.frame = ~0u;                      // the command buffer has other things now
}
enum Part { SOLID, STENCIL_SHADOW, OTHER };
static Part part_of(const Context &x, const Target &t) {
    const State &s = x.s;
    const bool *m = s.color.mask, all = m[0] && m[1] && m[2], none = !m[0] && !m[1] && !m[2];
    if (s.on.stencil && !s.depth.write && (none || !s.on.depth)) return STENCIL_SHADOW;
    return s.on.depth && s.depth.write && all && main_view(x, t) ? SOLID : OTHER;
}
static u64 hash(u64 h, const void *data, size_t size) {
    const u8 *p = static_cast<const u8 *>(data);
    u64 v;
    for (; size >= 8; size -= 8, p += 8) { std::memcpy(&v, p, 8); h = (h ^ v) * 0x9e3779b97f4a7c15; h ^= h >> 32; }
    v = 0; std::memcpy(&v, p, size);
    h = (h ^ v ^ u64(size) << 56) * 0x9e3779b97f4a7c15;
    return h ^ h >> 29;
}
static bool has_holes(Texture &t) {
    if (t.holes >= 0) return t.holes != 0;
    const Texture::Level &l = t.level[0][0];
    if (l.opaque || l.data.empty() || l.format == VK_FORMAT_BC1_RGB_UNORM_BLOCK || l.format == VK_FORMAT_BC1_RGBA_UNORM_BLOCK) { t.holes = 0; return false; }
    const std::vector<u8> p = pixels_of(l);
    size_t n = 0;
    for (size_t i = 3; i < p.size(); i += 4) n += p[i] < 128;
    t.holes = n > p.size() / 400;          // more than one pixel of a hundred
    return t.holes != 0;
}
static void camera_to_world(const float *turn, const float *v, float w, float *to) { for (int i = 0; i < 3; i++) to[i] = turn[i * 4] * v[0] + turn[i * 4 + 1] * v[1] + turn[i * 4 + 2] * v[2] + turn[i * 4 + 3] * w; }
// Fills all but the shape. False: not for the rays
static bool scene_piece(Context &x, const Shaders &h, const Target &t, RayPiece &p) {
    const State &s = x.s;
    if (!h.used[0] || h.used[0]->cube || (s.on.blend && s.color.destination != 0x303 && s.color.destination != 0)) return false;
    if (s.on.alpha && !s.on.cull && s.color.alpha_ref > 0.35f && s.color.alpha_ref < 0.45f) return false;      // grass: it waves, and there is too much of it
    const float *m = x.modelview[1].m;                  // the camera: the matrix under the one of each thing
    const float size = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
    if (size < 0.98f || size > 1.02f) return false;
    if (!rays_waiting()) {                              // the first one
        const Matrix &q = x.projection.back();
        float *c = scene_view.place, v[4];
        for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) c[i * 4 + j] = m[i * 4 + j]; c[i * 4 + 3] = -(m[i * 4] * m[12] + m[i * 4 + 1] * m[13] + m[i * 4 + 2] * m[14]); }
        scene_view.lens[0] = 1 / q.m[0]; scene_view.lens[1] = 1 / q.m[5];
        seen_at(t, s.viewport, v);
        const float top = float(t.height) - (v[1] + v[3]) * t.scale_y;
        scene_view.x = std::clamp(int(v[0] * t.scale_x + 0.5f), 0, int(t.width)); scene_view.y = std::clamp(int(top + 0.5f), 0, int(t.height));
        scene_view.width = std::min(int(v[2] * t.scale_x + 0.5f), int(t.width) - scene_view.x); scene_view.height = std::min(int(v[3] * t.scale_y + 0.5f), int(t.height) - scene_view.y);
        scene_view.fog[0] = scene_view.fog[1] = 0;
    }
    if (s.on.fog && s.fog.mode == 0x2601 && !scene_view.fog[1]) { scene_view.fog[0] = s.fog.start; scene_view.fog[1] = s.fog.end; std::memcpy(scene_view.fog_colour, s.fog.color, 12); }
    const float *turn = scene_view.place, *own = x.modelview.back().m;
    for (int j = 0; j < 4; j++) { float to[3]; camera_to_world(turn, own + j * 4, j == 3, to); for (int i = 0; i < 3; i++) p.place[i * 4 + j] = to[i]; }
    camera_to_world(turn, x.modelview[std::min<size_t>(2, x.modelview.size() - 1)].m + 12, 1, p.root);
    const LightState &l = s.light;
    p.lit = false; p.two_sided = !s.on.cull;
    for (int i = 0; i < 3; i++) { p.ambient[i] = s.on.lighting ? l.model[i] * l.ambient[i] : 0; p.emission[i] = s.on.lighting ? l.emission[i] : 1; }
    if (s.on.lighting) {
        for (int i = 0; i < LIGHTS; i++) if (s.on.light[i]) {
            const Light &o = l.light[i];
            RayLight n{};
            p.lit = true;
            if (o.position[3]) { const float at[3] = {o.position[0] / o.position[3], o.position[1] / o.position[3], o.position[2] / o.position[3]}; camera_to_world(turn, at, 1, n.at); }
            else { float d[3]; camera_to_world(turn, o.position, 0, d); for (int k = 0; k < 3; k++) n.at[k] = turn[k * 4 + 3] + d[k] * 1000; }
            float away = 0;
            for (int k = 0; k < 3; k++) { n.colour[k] = o.diffuse[k]; n.attenuation[k] = o.attenuation[k]; away += (n.at[k] - p.place[k * 4 + 3]) * (n.at[k] - p.place[k * 4 + 3]); }
            away = std::sqrt(away);
            n.size = away > 60 ? away * 0.012f : 0.1f;
            if (std::max({n.colour[0], n.colour[1], n.colour[2]}) > 0.01f) rays_light(n, p.ambient);
        }
        if (l.model[0] + l.model[1] + l.model[2] > 0.02f) p.lit = true;
    }
    auto picture = [](Texture *t, const std::shared_ptr<Texture> &owner, RayPicture &to) {
        if (!t || owner.get() != t || !t->image.view) return;
        if (!t->sampler) t->sampler = sampler(*t, false);
        to.keeps = owner; to.image = &t->image; to.sampler = t->sampler;
    };
    picture(h.used[0], x.unit[0].d2, p.picture);
    for (int i = 1; i < 3; i++) if (h.used[i]) { if (h.used[i]->cube) picture(h.used[i], x.unit[i].cube, p.mirror); else if (i == 1 && x.array[TEXCOORD + 1].on) picture(h.used[i], x.unit[i].d2, p.light); }
    if (p.light.image) p.lit = false;           // a room, also if the game puts its lights on it
    p.holes = s.on.alpha && !p.mirror.image && has_holes(*h.used[0]);
    return p.picture.image != nullptr;
}
static u32 array_address(const Array &a);
static u32 type_bytes(u32 t);
static void read_part(const Array &a, u32 from, u32 stride, u32 i, float *v) {
    const u8 *p = at<u8>(from + i * stride);
    v[0] = v[1] = v[2] = 0; v[3] = 1;
    for (u32 n = 0; n < std::min(a.size, 4u); n++) switch (a.type) {
        case 0x1406: std::memcpy(&v[n], p + n * 4, 4); break;
        case 0x1401: v[n] = float(p[n]) / (a.normalized ? 255.0f : 1.0f); break;
        case 0x1402: { int16_t k; std::memcpy(&k, p + n * 2, 2); v[n] = float(k) / (a.normalized ? 32767.0f : 1.0f); break; }
        default: break;
    }
}
static u32 triangles_of(u32 mode, const std::vector<u32> &in, std::vector<u32> &out) {      // lists of triangles only
    if (mode == 4) out.assign(in.begin(), in.end() - std::ptrdiff_t(in.size() % 3));
    else if (mode == 5 || mode == 8) { for (u32 i = 2; i < in.size(); i++) { u32 a = in[i - 2], b = in[i - 1], c = in[i]; if (a == b || b == c || a == c) continue; if (i & 1) std::swap(a, b); out.insert(out.end(), {a, b, c}); } }
    else if (mode == 6 || mode == 9) for (u32 i = 2; i < in.size(); i++) out.insert(out.end(), {in[0], in[i - 1], in[i]});
    else if (mode == 7) for (u32 i = 0; i + 3 < in.size(); i += 4) for (u32 j : {0, 1, 2, 0, 2, 3}) out.push_back(in[i + j]);
    return u32(out.size());
}
static void scene_arrays(Context &x, const Shaders &h, const Target &t, u32 mode, u32 low_index, u32 high_index, const u32 *index, u32 count) {
    if (mode < 4 || count < 3) return;
    const bool program = x.s.on.vertex_program && x.program, bones = program && x.program->text.find("boneArray") != std::string::npos;
    // Uneven surfaces are drawn more than once: with their light and nothing under them, then with what they mirror, then with the fog
    const bool first = x.s.color.source == 1 && x.s.color.destination == 0;
    if (program && !bones && !first) {
        if (x.s.color.source == 0x305 && x.s.color.destination == 1 && h.used[3] && h.used[3]->cube && x.unit[3].cube.get() == h.used[3] && h.used[3]->image.view) {
            Texture &c = *h.used[3];
            if (!c.sampler) c.sampler = sampler(c, false);
            rays_mirror(array_address(x.array[POSITION]), {x.unit[3].cube, &c.image, c.sampler});
        }
        return;                             // or water and the like, with pictures that are not colours
    }
    RayPiece p;
    if (!scene_piece(x, h, t, p)) return;
    if (program && !bones && !p.light.image) { p.lit = true; for (int i = 0; i < 3; i++) { p.ambient[i] = std::max(p.ambient[i], 0.25f); p.emission[i] = 0; } }
    p.from = array_address(x.array[POSITION]); p.bones = bones;
    static const int slots[] = {POSITION, NORMAL, TEXCOORD, TEXCOORD + 1, WEIGHT, SECONDARY};
    u32 from[6] = {}, stride[6] = {};
    u64 name = mode * 31 + count;
    for (int i = 0; i < 6; i++) {
        const Array &a = x.array[slots[i]];
        if (!a.on || (i >= 4 && !bones)) continue;
        from[i] = array_address(a);
        if (!from[i]) continue;
        const u32 bytes = a.size * type_bytes(a.type);
        stride[i] = a.stride ? a.stride : bytes;
        bool inside = false;                // of the same block of vertices as the positions
        if (i) inside = stride[i] == stride[0] && from[i] >= from[0] && from[i] + bytes <= from[0] + stride[0];
        if (!inside) {
            name = hash(name, at(from[i] + low_index * stride[i]), (high_index - low_index) * stride[i] + bytes);
        }
    }
    if (!from[0]) return;
    if (index) name = hash(name, index, count * 4); else name = hash(name, &low_index, 4);
    name ^= p.holes;
    p.thing = name;
    if (bones) name = hash(name, environment[16], sizeof environment[0] * 53);
    p.shape = name;
    if (!rays_know(name)) {
        std::vector<RayVertex> v(high_index - low_index + 1);
        for (u32 i = 0; i < v.size(); i++) {
            float a[4], n[4] = {0, 0, 0, 0}, uv[4] = {}, light[4] = {};
            read_part(x.array[POSITION], from[0], stride[0], low_index + i, a);
            if (from[1]) read_part(x.array[NORMAL], from[1], stride[1], low_index + i, n);
            if (from[2]) read_part(x.array[TEXCOORD], from[2], stride[2], low_index + i, uv);
            if (from[3]) read_part(x.array[TEXCOORD + 1], from[3], stride[3], low_index + i, light);
            if (bones && from[4] && from[5]) {      // the same as the vertex program of the game
                float weight[4], bone[4], place[3] = {}, normal[3] = {};
                read_part(x.array[WEIGHT], from[4], stride[4], low_index + i, weight); read_part(x.array[SECONDARY], from[5], stride[5], low_index + i, bone);
                for (int k = 0; k < 4; k++) {
                    if (!weight[k]) continue;
                    const int b = std::clamp(18 + int(std::floor(bone[k] * environment[16][2])), 0, 93);
                    for (int r = 0; r < 3; r++) {
                        const float *e = environment[b + r];
                        place[r] += weight[k] * (e[0] * a[0] + e[1] * a[1] + e[2] * a[2] + e[3] * a[3]);
                        normal[r] += weight[k] * (e[0] * n[0] + e[1] * n[1] + e[2] * n[2]);
                    }
                }
                std::memcpy(a, place, 12); std::memcpy(n, normal, 12);
            }
            RayVertex &o = v[i];
            std::memcpy(o.at, a, 12);
            const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            for (int k = 0; k < 3; k++) o.normal[k] = length > 0 ? i8(std::lround(n[k] / length * 127)) : i8(0);
            o.normal[3] = 0; o.uv[0] = uv[0]; o.uv[1] = uv[1]; o.light_uv[0] = light[0]; o.light_uv[1] = light[1]; o.colour = ~0u;
        }
        std::vector<u32> in(count), out;
        for (u32 i = 0; i < count; i++) in[i] = index ? index[i] - low_index : i;
        if (!triangles_of(mode, in, out)) return;
        rays_shape(name, std::move(v), std::move(out), p.holes, !bones);
    }
    rays_add(std::move(p));
}

static u32 array_address(const Array &a) {
    if (!a.buffer) return a.pointer;
    auto b = buffers.find(a.buffer);
    return b == buffers.end() ? 0 : b->second.first + a.pointer;
}
static u32 type_bytes(u32 t) { return t == 0x1400 || t == 0x1401 ? 1 : t == 0x1402 || t == 0x1403 ? 2 : t == 0x140a ? 8 : 4; }
static VkFormat array_format(const Array &a) {
    const u32 n = a.size - 1;
    static const VkFormat f[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT},
        s[] = {VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16_SSCALED, VK_FORMAT_R16G16B16A16_SSCALED},
        sn[] = {VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM};
    switch (a.type) {
    case 0x1406: return f[n & 3];
    case 0x1401: return a.normalized ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_USCALED;
    case 0x1402: return a.normalized ? sn[n & 3] : s[n & 3];
    default: note("vertex data of type %x", a.type); return VK_FORMAT_R32_SFLOAT;
    }
}
// Some characters have parts that glow, drawn with the rest of them: other solid things follow, and the rays have to wait for them.
// What is really transparent comes later, when the game no longer looks at the stencil of its shadows and has turned its lights off
struct Started { const char *by; bool blend, depth, write, stencil, lighting, color, main; };
static Started rays_started;                // by what, and its state
static u32 late_pieces;                     // solid things that came after that, so without rays
static bool glow_of_thing(Context &x) {
    const State &s = x.s;
    return s.on.blend && s.on.depth && !s.depth.write && s.color.mask[0] && (s.on.stencil || s.on.lighting) && main_view(x, *target_now(x));
}
// Before anything is drawn. False: not to be drawn, because rays make those shadows
static bool scene_before(Context &x) {
    if (!rays_waiting()) return true;
    const Part p = part_of(x, *target_now(x));
    if (p == STENCIL_SHADOW && scene_shadows()) return false;
    if (p == OTHER && !glow_of_thing(x)) {
        const State &s = x.s;
        if (!soft_shadows_now) rays_started = {"draw", s.on.blend, s.on.depth, s.depth.write, s.on.stencil, s.on.lighting, s.color.mask[0], main_view(x, *target_now(x))};
        scene_done(x);
    }
    return true;
}
static void draw_arrays(Context &x, u32 mode, u32 low_index, u32 high_index, const u32 *index, u32 count) {
    Shaders h;
    if (!count || !target_now(x)) return;
    if (!scene_before(x)) return;
    if (!ready(x, h)) return;
    if (rays_begun && part_of(x, *target_now(x)) == SOLID) late_pieces++;
    if (scene_wanted() && part_of(x, *target_now(x)) == SOLID) scene_arrays(x, h, *target_now(x), mode, low_index, high_index, index, count);
    Input in[SLOTS];
    struct Group { u32 from, end, stride; } groups[SLOTS];
    int group_of[SLOTS], n = 0;
    const u32 used = modules[h.vertex].attributes;
    for (int i = 0; i < SLOTS; i++) {
        group_of[i] = -1;
        const Array &a = x.array[i];
        const u32 p = array_address(a);
        if (!(used >> i & 1) || !a.on || !p) continue;
        const u32 bytes = a.size * type_bytes(a.type), stride = a.stride ? a.stride : bytes;
        int g = 0;          // arrays of one block of vertices go together
        for (; g < n; g++) if (groups[g].stride == stride) {
            u32 from = std::min(groups[g].from, p), end = std::max(groups[g].end, p + bytes);
            if (end - from <= stride) { groups[g].from = from; groups[g].end = end; break; }
        }
        if (g == n) groups[n++] = {p, p + bytes, stride};
        group_of[i] = g;
        in[i].format = array_format(a); in[i].stride = stride;
    }
    if (group_of[0] < 0) return;
    Slice slices[SLOTS];
    for (int g = 0; g < n; g++) {
        const u32 from = groups[g].from + low_index * groups[g].stride, size = (high_index - low_index) * groups[g].stride + groups[g].end - groups[g].from;
        slices[g] = stream(size, 16);
        std::memcpy(slices[g].p, at(from), size);
    }
    for (int i = 0; i < SLOTS; i++) if (used >> i & 1) {
        if (group_of[i] < 0) { in[i] = constant_input(x, i); continue; }
        in[i].buffer = slices[group_of[i]].buffer; in[i].offset = slices[group_of[i]].offset + array_address(x.array[i]) - groups[group_of[i]].from;
    }
    const Array &place = x.array[8];
    if (group_of[8] >= 0 && !x.s.on.depth && !x.s.on.vertex_program && !x.projection.back().m[11] && place.type == 0x1406 && place.size >= 2) {
        h.flat = true;
        const u32 step = place.stride ? place.stride : place.size * 4, first = array_address(place);
        for (u32 i = low_index; h.flat && i <= high_index; i++) { const float *p = at<float>(first + i * step); h.flat = p[0] > -0.002f && p[0] < 1.002f && p[1] > -0.002f && p[1] < 1.002f; }
    }
    static std::vector<u32> made;
    made.clear();
    VkPrimitiveTopology t = topology(mode, count, index, &made);
    if (!made.empty()) { index = made.data(); count = u32(made.size()); }
    if (!index) { draw(x, h, in, t, nullptr, VK_INDEX_TYPE_UINT16, count, 0); return; }
    // Few vertices: small indices, counted from the first vertex used
    if (high_index - low_index < 0xffff) {
        Slice s = stream(count * 2, 16);
        for (u32 i = 0; i < count; i++) static_cast<u16 *>(s.p)[i] = u16(index[i] - low_index);
        draw(x, h, in, t, &s, VK_INDEX_TYPE_UINT16, count, 0);
    } else {
        Slice s = stream(count * 4, 16);
        for (u32 i = 0; i < count; i++) static_cast<u32 *>(s.p)[i] = index[i] - low_index;
        draw(x, h, in, t, &s, VK_INDEX_TYPE_UINT32, count, 0);
    }
}
static void put_vertices(Context &x, u32 mode, const std::vector<Vertex> &v, const Shaders &h) {
    static const int part[SLOTS] = {0, -1, 1, 2, -1, -1, -1, -1, 3, 4, 5, 6, -1, -1, -1, -1};
    Slice s = stream(u32(v.size() * sizeof(Vertex)), 16);
    std::memcpy(s.p, v.data(), v.size() * sizeof(Vertex));
    Input in[SLOTS];
    const u32 used = modules[h.vertex].attributes;
    for (int i = 0; i < SLOTS; i++) if (used >> i & 1) {
        if (part[i] < 0) in[i] = constant_input(x, i);
        else in[i] = {VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(Vertex), s.buffer, s.offset + VkDeviceSize(part[i]) * 16};
    }
    static std::vector<u32> made;
    made.clear();
    VkPrimitiveTopology t = topology(mode, u32(v.size()), nullptr, &made);
    if (made.empty()) { if (mode < 6 || mode == 8) draw(x, h, in, t, nullptr, VK_INDEX_TYPE_UINT16, u32(v.size()), 0); return; }
    Slice n = stream(u32(made.size() * 4), 16);
    std::memcpy(n.p, made.data(), made.size() * 4);
    draw(x, h, in, t, &n, VK_INDEX_TYPE_UINT32, u32(made.size()), 0);
}
// The pictures behind the menus are made for 4:3. On a wider screen the picture keeps its shape in the middle,
// and what is near its sides goes on, turned as in a mirror, to the sides of the screen. On a taller one, above and below.
static bool widen(const Context &x, const std::vector<Vertex> &v, const Texture *t, std::vector<Vertex> &out) {
    if (v.size() != 4 || !t || t->level[0][0].data.empty() || !x.window || x.pbuffer) return false;
    Target &s = *target_of(x.window);
    const float middle = float(s.game_height) * 4 / 3 / float(s.game_width);     // how much of the width 4:3 takes; more than 1: too tall
    const i32 *view = x.s.viewport;         // the whole screen, or a panel as high as the screen in its middle: the main menu
    const bool whole = !view[0] && !view[1] && view[2] == i32(s.game_width) && view[3] == i32(s.game_height);
    if (!whole) {
        float w[4];
        seen_at(s, view, w);
        if ((std::abs(w[1]) > 2 || std::abs(w[3] - float(s.game_height)) > 4) && (std::abs(w[0]) > 2 || std::abs(w[2] - float(s.game_width)) > 4)) return false;
        if (std::abs(w[2] * 3 - w[3] * 4) > 12 || std::abs(w[0] * 2 + w[2] - float(s.game_width)) > 4 || std::abs(w[1] * 2 + w[3] - float(s.game_height)) > 4) return false;
    }
    const Matrix m = x.projection.back() * x.modelview.back();
    if (m.m[3] || m.m[7] || m.m[11]) return false;                               // seen in perspective
    int left = 0;
    for (const Vertex &p : v) {
        const float a = m.m[0] * p.v[0][0] + m.m[4] * p.v[0][1] + m.m[8] * p.v[0][2] + m.m[12], b = m.m[1] * p.v[0][0] + m.m[5] * p.v[0][1] + m.m[9] * p.v[0][2] + m.m[13];
        if (std::abs(std::abs(a) - 1) > 0.004f || std::abs(std::abs(b) - 1) > 0.004f || std::abs(p.v[3][0] - (a > 0)) > 0.004f) return false;
        left += a < 0;
    }
    if (left != 2) return false;
    const Image &image = t->image;
    if (whole && s.zoom == 1 && s.game_height > 600 && int(s.game_width) == display().game_width && image.width >= 512) {
        s.zoom = std::min(float(s.game_height) / 600, float(s.game_width) / 800);
        static int told; if (told++ < 2) note("a menu: picture %ux%u", image.width, image.height);
    }
    if (middle > 0.98f && middle < 1.02f) return false;
    const int k = middle > 1;                // the direction with too much room: across or down
    float at_0 = 0, at_1 = 0;
    for (const Vertex &p : v) (p.v[3][k] > 0.5f ? at_1 : at_0) = p.v[0][k];
    const float taken = k ? 1 / middle : middle, side = (1 - taken) / 2, shown = std::min(side / taken, 0.09f);      // no more, or parts of the picture are seen twice
    const float place[4] = {0, side, 1 - side, 1}, picture[4][2] = {{shown, 0}, {0, 1}, {1, 1 - shown}, {}};
    for (int q = 0; q < 3; q++) for (Vertex p : v) {
        const int far_end = p.v[3][k] > 0.5f;
        p.v[0][k] = at_0 + (at_1 - at_0) * place[q + far_end]; p.v[3][k] = picture[q][far_end];
        out.push_back(p);
    }
    return true;
}
// In the texture the letters of a row touch the ones of the next row. Drawn larger, a line of those would show above and
// below them: the edges are left out, by so many pixels of the texture
static void trim_letter(Vertex *v, float height) {
    int low = 0, high = 0;
    for (int i = 1; i < 4; i++) { if (v[i].v[3][1] < v[low].v[3][1]) low = i; if (v[i].v[3][1] > v[high].v[3][1]) high = i; }
    const float v0 = v[low].v[3][1], v1 = v[high].v[3][1], y0 = v[low].v[0][1], y1 = v[high].v[0][1], cut = 0.6f / std::max((v1 - v0) * height, 4.0f);
    for (int i = 0; i < 4; i++) {
        const bool top = v[i].v[3][1] > (v0 + v1) / 2;
        v[i].v[3][1] = top ? v1 - (v1 - v0) * cut : v0 + (v1 - v0) * cut;
        v[i].v[0][1] = top ? y1 - (y1 - y0) * cut : y0 + (y1 - y0) * cut;
    }
}
static void draw_vertices(Context &x, u32 mode, const std::vector<Vertex> &given) {     // glBegin .. glEnd
    Shaders h;
    if (given.empty() || !target_now(x) || !scene_before(x) || !ready(x, h)) return;
    std::vector<Vertex> wide;
    if (mode == GL_QUADS && !x.s.on.vertex_program && widen(x, given, h.used[0], wide)) {
        // on the whole screen, whatever the part it was meant for
        i32 old[4];
        Target &t = *target_of(x.window);
        const float zoom = t.zoom;
        std::memcpy(old, x.s.viewport, sizeof old);
        x.s.viewport[0] = x.s.viewport[1] = 0; x.s.viewport[2] = i32(t.game_width); x.s.viewport[3] = i32(t.game_height); t.zoom = 1;
        put_vertices(x, mode, wide, h);
        std::memcpy(x.s.viewport, old, sizeof old); t.zoom = zoom;
        return;
    }
    if (!x.s.on.depth && !x.s.on.vertex_program && !x.projection.back().m[11]) {
        h.flat = true;
        for (const Vertex &p : given) h.flat &= p.v[3][0] > -0.002f && p.v[3][0] < 1.002f && p.v[3][1] > -0.002f && p.v[3][1] < 1.002f;
    }
    if (mode == GL_QUADS && h.used[0] && h.used[0]->times > 1) {        // letters
        std::vector<Vertex> cut = given;
        for (size_t i = 0; i + 4 <= cut.size(); i += 4) trim_letter(&cut[i], float(h.used[0]->image.height) / float(h.used[0]->times));
        put_vertices(x, mode, cut, h);
        return;
    }
    put_vertices(x, mode, given, h);
}

// ---- Contexts
static Context &cx() {
    static Context *none;               // calls with no context do nothing that can be seen
    if (now) return *now;
    if (!none) { note("OpenGL without a context"); none = new Context; }
    return *none;
}
static void swap(SDL_Window *w) {
    TURN;
    for (auto &c : contexts) if (c && c->window == w) scene_done(*c);
    static int told; static u32 told_at;
    if (late_pieces && told < 40 && SDL_GetTicks() - told_at > 2000) {
        const Started &r = rays_started;
        told++; told_at = SDL_GetTicks(); note("rays: %u things came too late, after a %s, blend %d depth %d write %d stencil %d lighting %d color %d main %d", late_pieces, r.by ? r.by : "?", r.blend, r.depth, r.write, r.stencil, r.lighting, r.color, r.main);
    }
    late_pieces = 0; rays_begun = soft_shadows_now = false;
    rays_end();
    Target &t = *target_of(w);
    if (int(t.game_width) == display().game_width && int(t.game_height) == display().game_height) menu_zoom = t.zoom;
    t.zoom = 1;
    present(t, swap_interval);
}
static void closing(SDL_Window *w) {
    TURN;
    if (!gpu.device) return;
    target_drop(w);
    for (auto &c : contexts) if (c && c->window == w) c->window = nullptr;
}
static std::map<u32, std::shared_ptr<Pbuffer>> pbuffers;
constexpr u32 PBUFFER_DC = 0x7b000000;     // more than any window
static SDL_Window *window_of_dc(u32 dc) { SDL_Window *w = dc ? sdl_window_of(dc - 1) : nullptr; return w ? w : sdl_window(); }
static u32 win_wglCreateContext(u32 dc) {
    TURN; VideoTurn video;
    renderer_start(window_of_dc(dc));
    contexts.push_back(std::make_unique<Context>());
    return u32(contexts.size());
}
static u32 win_wglDeleteContext(u32 c) {
    TURN;
    if (!c || c > contexts.size() || !contexts[c - 1]) return 0;
    if (now_id == c) { now = nullptr; now_id = 0; }
    bound.context = nullptr;
    contexts[c - 1].reset();
    return 1;
}
static u32 win_wglMakeCurrent(u32 dc, u32 c) {
    TURN; VideoTurn video;
    if (c > contexts.size() || (c && !contexts[c - 1])) return 0;
    now = c ? contexts[c - 1].get() : nullptr; now_id = c; now_dc = c ? dc : 0;
    if (!now) return 1;
    if (auto p = pbuffers.find(dc - PBUFFER_DC); p != pbuffers.end()) { now->pbuffer = p->second; return 1; }
    now->pbuffer.reset();
    now->window = window_of_dc(dc);
    if (!now->s.viewport[2] && now->window) { now->s.viewport[2] = i32(target_of(now->window)->game_width); now->s.viewport[3] = i32(target_of(now->window)->game_height); }
    return 1;
}
static u32 win_wglShareLists(u32, u32) { return 1; }
static u32 win_wglGetCurrentContext() { return now_id; }
static u32 win_wglGetCurrentDC() { return now_dc; }
static std::shared_ptr<Texture> &bound_texture(u32 target);
static void define(Texture &t, u32 face, u32 n, u32 w, u32 h, VkFormat format, bool opaque);
static void copy_target(Target &s, u32 target, u32 n, i32 tx, i32 ty, i32 x, i32 y, i32 w, i32 h);
static u32 win_wglSwapIntervalEXT(i32 n) { swap_interval = n != 0; return 1; }
static u32 win_wglGetSwapIntervalEXT() { return u32(swap_interval); }
static u32 text(const std::string &s) { u32 p = guest_alloc(u32(s.size() + 1)); std::memcpy(at(p), s.c_str(), s.size() + 1); return p; }
static u32 win_wglGetExtensionsStringARB(u32) { static u32 p = text("WGL_ARB_extensions_string WGL_ARB_pixel_format WGL_ARB_multisample WGL_ARB_pbuffer WGL_ARB_render_texture WGL_ARB_make_current_read WGL_EXT_swap_control"); return p; }
static u32 win_glGetString(u32 what) {
    static std::map<u32, u32> made;
    u32 &p = made[what];
    if (!p) switch (what) {
        case GL_VENDOR: p = text("KOTOR Reforged"); break;
        case GL_RENDERER: p = text(std::string("Vulkan ") + gpu.properties.deviceName); break;
        case GL_VERSION: p = text("1.5.0 Vulkan"); break;
        case GL_EXTENSIONS: p = text("GL_ARB_depth_texture GL_ARB_multisample GL_ARB_multitexture GL_ARB_texture_compression GL_ARB_vertex_buffer_object GL_ARB_vertex_program GL_ATI_fragment_shader GL_EXT_bgra "
            "GL_EXT_compiled_vertex_array GL_EXT_fog_coord GL_EXT_secondary_color GL_EXT_stencil_two_side GL_EXT_texture_compression_s3tc GL_EXT_texture_cube_map "
            "GL_EXT_texture_env_combine GL_EXT_texture_filter_anisotropic GL_SGIS_generate_mipmap "); break;
        default: p = text(""); break;
    }
    return p;
}

// ---- Antialiasing and pictures without a window
static u32 win_wglChoosePixelFormatARB(u32, const u32 *what, const float *, u32 most, u32 *formats, u32 *count) {
    TURN;
    u32 wanted = 1, format = 1;
    for (; what && *what; what += 2) if (*what == 0x2042) wanted = std::max(what[1], 1u);
    const u32 n = samples_for(wanted);
    for (u32 i = n; i > 1; i /= 2) format++;
    *count = n && most ? 1 : 0;
    if (*count) *formats = format;
    return 1;
}
static u32 win_wglGetPixelFormatAttribivARB(u32, i32 format, i32, u32 n, const u32 *what, i32 *out) {
    for (u32 i = 0; i < n; i++) switch (what[i]) {
        case 0x2042: out[i] = format > 1 ? 1 << (format - 1) : 0; break;            // samples
        case 0x2041: case 0x2001: case 0x2010: case 0x2011: case 0x202d: case 0x2071: out[i] = what[i] != 0x2041 || format > 1; break;
        case 0x2014: out[i] = 32; break; case 0x2015: case 0x2017: case 0x2019: case 0x201b: case 0x2023: out[i] = 8; break; case 0x2022: out[i] = 24; break;
        case 0x2003: out[i] = 0x2027; break;
        default: out[i] = 0;
    }
    return 1;
}
static u32 win_wglCreatePbufferARB(u32, i32, i32 w, i32 h, const i32 *) {
    TURN;
    static u32 next = 1;
    if (w <= 0 || h <= 0) return 0;
    auto p = std::make_shared<Pbuffer>();
    target_make(p->target, u32(w), u32(h), 1);
    p->target.game_width = u32(w); p->target.game_height = u32(h);
    pbuffers[next] = p;
    return next++;
}
static u32 win_wglGetPbufferDCARB(u32 p) { TURN; return pbuffers.count(p) ? PBUFFER_DC + p : 0; }
static u32 win_wglReleasePbufferDCARB(u32, u32) { return 1; }
static u32 win_wglDestroyPbufferARB(u32 p) { TURN; return pbuffers.erase(p) != 0; }
static u32 win_wglQueryPbufferARB(u32 p, i32 what, i32 *out) {
    TURN;
    auto i = pbuffers.find(p);
    if (i == pbuffers.end()) return 0;
    *out = what == 0x2034 ? i32(i->second->target.width) : what == 0x2035 ? i32(i->second->target.height) : 0;
    return 1;
}
// The game always reads from what it draws on
static u32 win_wglMakeContextCurrentARB(u32 dc, u32, u32 c) { return win_wglMakeCurrent(dc, c); }
// A copy: the game draws on it again only after it has released it
static u32 win_wglBindTexImageARB(u32 p, i32) {
    TURN;
    auto i = pbuffers.find(p);
    if (i == pbuffers.end()) return 0;
    Target &s = i->second->target;
    Texture &t = *bound_texture(GL_TEXTURE_2D);
    const Texture::Level &l = t.level[0][0];
    if (l.width != s.width || l.height != s.height || l.format != VK_FORMAT_R8G8B8A8_UNORM || l.opaque) { t.base = 3; define(t, 0, 0, s.width, s.height, VK_FORMAT_R8G8B8A8_UNORM, false); }
    t.level[0][0].given = false;
    copy_target(s, GL_TEXTURE_2D, 0, 0, 0, 0, 0, i32(s.width), i32(s.height));
    return 1;
}
static u32 win_wglReleaseTexImageARB(u32, i32) { return 1; }

// ---- Simple state
static void enable(u32 what, bool v) {
    Context &x = cx();
    Enables &on = x.s.on;
    const u32 u = x.s.unit;
    if (what >= 0x4000 && what < 0x4000 + LIGHTS) { on.light[what - 0x4000] = v; return; }
    switch (what) {
    case GL_LIGHTING: on.lighting = v; break;
    case GL_FOG: on.fog = v; break;
    case GL_BLEND: on.blend = v; break;
    case GL_ALPHA_TEST: on.alpha = v; break;
    case GL_DEPTH_TEST: on.depth = v; break;
    case GL_STENCIL_TEST: on.stencil = v; break;
    case GL_STENCIL_TEST_TWO_SIDE_EXT: on.two_side = v; break;
    case GL_CULL_FACE: on.cull = v; break;
    case GL_NORMALIZE: case GL_RESCALE_NORMAL: on.normalize = v; break;
    case GL_COLOR_MATERIAL: on.color_material = v; break;
    case GL_COLOR_SUM: on.secondary = v; break;
    case GL_VERTEX_PROGRAM_ARB: on.vertex_program = v; break;
    case GL_FRAGMENT_SHADER_ATI: if (on.fragment_shader != v) x.changed = true; on.fragment_shader = v; break;
    case GL_TEXTURE_1D: if (u < UNITS) on.d1[u] = v; break;
    case GL_TEXTURE_2D: if (u < UNITS) on.d2[u] = v; break;
    case GL_TEXTURE_CUBE_MAP: if (u < UNITS) on.cube[u] = v; break;
    case GL_TEXTURE_GEN_S: case GL_TEXTURE_GEN_T: case GL_TEXTURE_GEN_R: case GL_TEXTURE_GEN_Q: if (u < UNITS) on.generate[u][what - GL_TEXTURE_GEN_S] = v; break;
    case GL_DITHER: case GL_LINE_SMOOTH: case GL_POINT_SMOOTH: case GL_POLYGON_SMOOTH: case GL_MULTISAMPLE: break;
    default: { static std::set<u32> said; if (said.insert(what).second) note("glEnable/glDisable %x is not made", what); }
    }
}
static void win_glEnable(u32 what) { enable(what, true); }
static void win_glDisable(u32 what) { enable(what, false); }
static u32 win_glIsEnabled(u32 what) {
    const Context &x = cx();
    const Enables &on = x.s.on;
    const u32 u = std::min<u32>(x.s.unit, UNITS - 1);
    if (what >= 0x4000 && what < 0x4000 + LIGHTS) return on.light[what - 0x4000];
    switch (what) {
    case GL_LIGHTING: return on.lighting; case GL_FOG: return on.fog; case GL_BLEND: return on.blend; case GL_ALPHA_TEST: return on.alpha; case GL_DEPTH_TEST: return on.depth;
    case GL_STENCIL_TEST: return on.stencil; case GL_CULL_FACE: return on.cull; case GL_NORMALIZE: return on.normalize; case GL_COLOR_MATERIAL: return on.color_material;
    case GL_VERTEX_PROGRAM_ARB: return on.vertex_program; case GL_FRAGMENT_SHADER_ATI: return on.fragment_shader; case GL_TEXTURE_2D: return on.d2[u]; case GL_TEXTURE_CUBE_MAP: return on.cube[u];
    case GL_VERTEX_ARRAY: return x.array[POSITION].on; case GL_NORMAL_ARRAY: return x.array[NORMAL].on; case GL_COLOR_ARRAY: return x.array[COLOR].on;
    case GL_TEXTURE_COORD_ARRAY: return x.array[TEXCOORD + (x.client_unit & 7)].on;
    default: note("glIsEnabled %x", what); return 0;
    }
}
static void win_glPushAttrib(u32 mask) { Context &x = cx(); x.saved.emplace_back(mask, x.s); }
static void win_glPopAttrib() {
    Context &x = cx();
    if (x.saved.empty()) { x.error = GL_STACK_UNDERFLOW; return; }
    const u32 m = x.saved.back().first;
    const State o = x.saved.back().second;
    x.saved.pop_back();
    if (m & GL_ENABLE_BIT) x.s.on = o.on;
    if (m & GL_COLOR_BUFFER_BIT) { x.s.color = o.color; x.s.on.blend = o.on.blend; x.s.on.alpha = o.on.alpha; }
    if (m & GL_FOG_BIT) { x.s.fog = o.fog; x.s.on.fog = o.on.fog; }
    if (m & GL_DEPTH_BUFFER_BIT) { x.s.depth = o.depth; x.s.on.depth = o.on.depth; }
    if (m & GL_STENCIL_BUFFER_BIT) { x.s.stencil = o.stencil; x.s.on.stencil = o.on.stencil; }
    if (m & GL_POLYGON_BIT) { x.s.polygon = o.polygon; x.s.on.cull = o.on.cull; }
    if (m & GL_LIGHTING_BIT) { x.s.light = o.light; x.s.on.lighting = o.on.lighting; std::memcpy(x.s.on.light, o.on.light, sizeof o.on.light); x.s.on.color_material = o.on.color_material; }
    if (m & GL_VIEWPORT_BIT) std::memcpy(x.s.viewport, o.viewport, sizeof o.viewport);
    if (m & GL_TRANSFORM_BIT) { x.s.matrix_mode = o.matrix_mode; x.s.on.normalize = o.on.normalize; }
    if (m & GL_LINE_BIT) x.s.line = o.line;
    if (m & GL_POINT_BIT) x.s.point = o.point;
    if (m & GL_TEXTURE_BIT) { x.s.unit = o.unit; for (int i = 0; i < UNITS; i++) { x.s.on.d1[i] = o.on.d1[i]; x.s.on.d2[i] = o.on.d2[i]; x.s.on.cube[i] = o.on.cube[i]; std::memcpy(x.s.on.generate[i], o.on.generate[i], sizeof o.on.generate[i]); } }
    x.changed = true;
}
static void win_glAlphaFunc(u32 f, float r) { Context &x = cx(); x.s.color.alpha_func = f; if (x.s.color.alpha_ref != r) { x.s.color.alpha_ref = r; x.changed = true; } }
static void win_glBlendFunc(u32 a, u32 b) { ColorState &c = cx().s.color; c.source = a; c.destination = b; }
static void win_glColorMask(u32 r, u32 g, u32 b, u32 a) { bool *m = cx().s.color.mask; m[0] = r & 255; m[1] = g & 255; m[2] = b & 255; m[3] = a & 255; }
static void win_glClearColor(float r, float g, float b, float a) { float *c = cx().s.color.clear; c[0] = r; c[1] = g; c[2] = b; c[3] = a; }
static void win_glClearStencil(u32 v) { cx().s.stencil.clear = v; }
static void win_glClearDepth(double v) { cx().s.depth.clear = float(v); }
static void win_glDepthFunc(u32 f) { cx().s.depth.func = f; }
static void win_glDepthMask(u32 v) { cx().s.depth.write = v & 255; }
static void win_glCullFace(u32 f) { cx().s.polygon.cull = f; }
static void win_glFrontFace(u32 f) { cx().s.polygon.front = f; }
static void win_glPolygonMode(u32, u32 m) { cx().s.polygon.mode = m; }
static void win_glLineWidth(float w) { cx().s.line = w; }
static void win_glPointSize(float w) { Context &x = cx(); x.s.point = w; x.changed = true; }
static void win_glViewport(i32 a, i32 b, i32 w, i32 h) { i32 *v = cx().s.viewport; v[0] = a; v[1] = b; v[2] = w; v[3] = h; }
template <class F> static void stencil_faces(F f) {
    State &s = cx().s;
    if (s.on.two_side) f(s.stencil.face[s.stencil.active]);
    else { f(s.stencil.face[0]); f(s.stencil.face[1]); }
}
static void win_glActiveStencilFaceEXT(u32 f) { cx().s.stencil.active = f == 0x405; }
static void win_glStencilFunc(u32 f, i32 r, u32 m) { stencil_faces([&](StencilFace &s) { s.func = f; s.ref = u32(r); s.mask = m; }); }
static void win_glStencilOp(u32 a, u32 b, u32 c) { stencil_faces([&](StencilFace &s) { s.fail = a; s.zfail = b; s.pass = c; }); }
static void win_glStencilMask(u32 m) { stencil_faces([&](StencilFace &s) { s.write = m; }); }
static void fog(u32 what, const float *v) {
    Context &x = cx();
    FogState &f = x.s.fog;
    switch (what) {
    case GL_FOG_MODE: f.mode = u32(v[0]); break; case GL_FOG_DENSITY: f.density = v[0]; break; case GL_FOG_START: f.start = v[0]; break; case GL_FOG_END: f.end = v[0]; break;
    case GL_FOG_COLOR: std::memcpy(f.color, v, 16); for (float &c : f.color) c = std::clamp(c, 0.0f, 1.0f); break; case GL_FOG_COORDINATE_SOURCE: f.coordinate = u32(v[0]); break;
    default: break;
    }
    x.changed = true;
}
static void win_glFogf(u32 w, float v) { fog(w, &v); }
static void win_glFogi(u32 w, i32 v) { float n = float(v); fog(w, &n); }
static void win_glFogfv(u32 w, const float *v) { fog(w, v); }

// ---- Lights
static void win_glLightfv(u32 light, u32 what, const float *v) {
    Context &x = cx();
    if (light < 0x4000 || light >= 0x4000 + LIGHTS) return;
    Light &l = x.s.light.light[light - 0x4000];
    x.changed = true;
    switch (what) {
    case GL_AMBIENT: std::memcpy(l.ambient, v, 16); break;
    case GL_DIFFUSE: std::memcpy(l.diffuse, v, 16); break;
    case GL_SPECULAR: std::memcpy(l.specular, v, 16); break;
    case GL_POSITION: { const float *m = x.modelview.back().m; for (int i = 0; i < 4; i++) l.position[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i] * v[3]; break; }
    case GL_CONSTANT_ATTENUATION: case GL_LINEAR_ATTENUATION: case GL_QUADRATIC_ATTENUATION: l.attenuation[what - GL_CONSTANT_ATTENUATION] = v[0]; break;
    default: if (what != GL_SPOT_CUTOFF || v[0] != 180) note("glLight %x is not made", what);
    }
}
static void win_glLightModelfv(u32 what, const float *v) { if (what == GL_LIGHT_MODEL_AMBIENT) { std::memcpy(cx().s.light.model, v, 16); cx().changed = true; } }
static void win_glMaterialfv(u32 face, u32 what, const float *v) {
    if (face == GL_BACK) return;
    Context &x = cx();
    LightState &l = x.s.light;
    x.changed = true;
    if (what == GL_AMBIENT || what == GL_AMBIENT_AND_DIFFUSE) std::memcpy(l.ambient, v, 16);
    if (what == GL_DIFFUSE || what == GL_AMBIENT_AND_DIFFUSE) std::memcpy(l.diffuse, v, 16);
    if (what == GL_SPECULAR) std::memcpy(l.specular, v, 16);
    if (what == GL_EMISSION) std::memcpy(l.emission, v, 16);
    if (what == GL_SHININESS) l.shininess = v[0];
}
static void win_glColorMaterial(u32, u32 mode) { cx().s.light.color_material = mode; }

// ---- Matrices
static std::vector<Matrix> &stack() {
    Context &x = cx();
    x.changed = true;
    return x.s.matrix_mode == GL_PROJECTION ? x.projection : x.s.matrix_mode == GL_TEXTURE ? x.texture[std::min<u32>(x.s.unit, UNITS - 1)] : x.modelview;
}
static void multiply(const Matrix &m) { Matrix &t = stack().back(); t = t * m; }
static void win_glMatrixMode(u32 m) { cx().s.matrix_mode = m; }
static void win_glLoadIdentity() { stack().back() = Matrix(); }
static void win_glPushMatrix() { auto &s = stack(); Matrix m = s.back(); s.push_back(m); }
static void win_glPopMatrix() { auto &s = stack(); if (s.size() > 1) s.pop_back(); else cx().error = GL_STACK_UNDERFLOW; }
static void win_glMultMatrixf(const float *v) { Matrix m; std::memcpy(m.m, v, 64); multiply(m); }
static void win_glTranslatef(float a, float b, float c) { Matrix m; m.m[12] = a; m.m[13] = b; m.m[14] = c; multiply(m); }
static void win_glScalef(float a, float b, float c) { Matrix m; m.m[0] = a; m.m[5] = b; m.m[10] = c; multiply(m); }
static void win_glRotatef(float angle, float a, float b, float c) {
    float n = std::sqrt(a * a + b * b + c * c);
    if (n == 0) return;
    a /= n; b /= n; c /= n;
    const float r = angle * 3.14159265358979323846f / 180, s = std::sin(r), k = std::cos(r), t = 1 - k;
    Matrix m;
    m.m[0] = a * a * t + k; m.m[1] = b * a * t + c * s; m.m[2] = a * c * t - b * s;
    m.m[4] = a * b * t - c * s; m.m[5] = b * b * t + k; m.m[6] = b * c * t + a * s;
    m.m[8] = a * c * t + b * s; m.m[9] = b * c * t - a * s; m.m[10] = c * c * t + k;
    multiply(m);
}
static void win_glOrtho(double l, double r, double b, double t, double n, double f) {
    if (l == r || b == t || n == f) return;
    Matrix m;
    m.m[0] = float(2 / (r - l)); m.m[5] = float(2 / (t - b)); m.m[10] = float(-2 / (f - n));
    m.m[12] = float(-(r + l) / (r - l)); m.m[13] = float(-(t + b) / (t - b)); m.m[14] = float(-(f + n) / (f - n));
    multiply(m);
}
static void win_gluPerspective(double angle, double aspect, double near_, double far_) {
    const double f = 1 / std::tan(angle * 3.14159265358979323846 / 360);
    Matrix m;
    m.m[0] = float(f / aspect); m.m[5] = float(f); m.m[10] = float((far_ + near_) / (near_ - far_)); m.m[11] = -1; m.m[14] = float(2 * far_ * near_ / (near_ - far_)); m.m[15] = 0;
    multiply(m);
}
static u32 win_gluErrorString(u32) { static u32 p = text("OpenGL error"); return p; }

// ---- Vertices one at a time
static void set_current(int slot, float a, float b, float c, float d) { float *v = cx().current[slot & 15]; v[0] = a; v[1] = b; v[2] = c; v[3] = d; }
static void vertex(float a, float b, float c, float d) {
    Context &x = cx();
    Vertex v;
    v.v[0][0] = a; v.v[0][1] = b; v.v[0][2] = c; v.v[0][3] = d;
    std::memcpy(v.v[1], x.current[NORMAL], 32);     // normal and colour
    std::memcpy(v.v[3], x.current[TEXCOORD], 64);
    x.vertices.push_back(v);
}
static void win_glBegin(u32 mode) { Context &x = cx(); x.mode = mode; x.vertices.clear(); }
static void win_glEnd() { TURN; Context &x = cx(); draw_vertices(x, x.mode, x.vertices); x.vertices.clear(); }
static void win_glVertex3f(float a, float b, float c) { vertex(a, b, c, 1); }
static void win_glVertex3fv(const float *v) { vertex(v[0], v[1], v[2], 1); }
static void win_glVertex4f(float a, float b, float c, float d) { vertex(a, b, c, d); }
static void win_glColor3f(float a, float b, float c) { set_current(COLOR, a, b, c, 1); }
static void win_glColor4f(float a, float b, float c, float d) { set_current(COLOR, a, b, c, d); }
static void win_glColor4fv(const float *v) { set_current(COLOR, v[0], v[1], v[2], v[3]); }
static void win_glColor4ubv(const u8 *v) { set_current(COLOR, v[0] / 255.0f, v[1] / 255.0f, v[2] / 255.0f, v[3] / 255.0f); }
static void win_glSecondaryColor3fvEXT(const float *v) { set_current(SECONDARY, v[0], v[1], v[2], 1); }
static void win_glNormal3f(float a, float b, float c) { set_current(NORMAL, a, b, c, 1); }
static void win_glNormal3fv(const float *v) { set_current(NORMAL, v[0], v[1], v[2], 1); }
static void win_glFogCoordfEXT(float v) { set_current(FOG_COORD, v, 0, 0, 1); }
static void win_glTexCoord2f(float a, float b) { set_current(TEXCOORD, a, b, 0, 1); }
static int unit_slot(u32 t) { return TEXCOORD + int((t - 0x84c0) & 7); }
static void win_glMultiTexCoord2fARB(u32 t, float a, float b) { set_current(unit_slot(t), a, b, 0, 1); }
static void win_glMultiTexCoord2fvARB(u32 t, const float *v) { set_current(unit_slot(t), v[0], v[1], 0, 1); }
static void win_glMultiTexCoord2iARB(u32 t, i32 a, i32 b) { set_current(unit_slot(t), float(a), float(b), 0, 1); }
static void win_glMultiTexCoord3fARB(u32 t, float a, float b, float c) { set_current(unit_slot(t), a, b, c, 1); }
static void win_glMultiTexCoord3fvARB(u32 t, const float *v) { set_current(unit_slot(t), v[0], v[1], v[2], 1); }
static void win_glMultiTexCoord4fvARB(u32 t, const float *v) { set_current(unit_slot(t), v[0], v[1], v[2], v[3]); }
static void attribute(u32 i, float a, float b, float c, float d) { if (i) set_current(int(i), a, b, c, d); else vertex(a, b, c, d); }
static void win_glVertexAttrib1fARB(u32 i, float a) { attribute(i, a, 0, 0, 1); }
static void win_glVertexAttrib2fARB(u32 i, float a, float b) { attribute(i, a, b, 0, 1); }
static void win_glVertexAttrib3fARB(u32 i, float a, float b, float c) { attribute(i, a, b, c, 1); }
static void win_glVertexAttrib4fARB(u32 i, float a, float b, float c, float d) { attribute(i, a, b, c, d); }
static void win_glVertexAttrib1fvARB(u32 i, const float *v) { attribute(i, v[0], 0, 0, 1); }
static void win_glVertexAttrib2fvARB(u32 i, const float *v) { attribute(i, v[0], v[1], 0, 1); }
static void win_glVertexAttrib3fvARB(u32 i, const float *v) { attribute(i, v[0], v[1], v[2], 1); }
static void win_glVertexAttrib4fvARB(u32 i, const float *v) { attribute(i, v[0], v[1], v[2], v[3]); }
static void win_glVertexAttrib4ubvARB(u32 i, const u8 *v) { attribute(i, v[0], v[1], v[2], v[3]); }
static void win_glVertexAttrib4NubvARB(u32 i, const u8 *v) { attribute(i, v[0] / 255.0f, v[1] / 255.0f, v[2] / 255.0f, v[3] / 255.0f); }
static void win_glVertexAttrib4NubARB(u32 i, u32 a, u32 b, u32 c, u32 d) { attribute(i, (a & 255) / 255.0f, (b & 255) / 255.0f, (c & 255) / 255.0f, (d & 255) / 255.0f); }

// ---- Vertices in memory
static void pointer(u32 slot, u32 size, u32 type, u32 stride, u32 p, bool normalized) {
    Context &x = cx();
    Array &a = x.array[slot & 15];
    a.size = size; a.type = type; a.stride = stride; a.pointer = p; a.normalized = normalized; a.buffer = x.buffer;
}
static void win_glVertexPointer(u32 n, u32 t, u32 s, u32 p) { pointer(POSITION, n, t, s, p, false); }
static void win_glNormalPointer(u32 t, u32 s, u32 p) { pointer(NORMAL, 3, t, s, p, true); }
static void win_glColorPointer(u32 n, u32 t, u32 s, u32 p) { pointer(COLOR, n, t, s, p, true); }
static void win_glTexCoordPointer(u32 n, u32 t, u32 s, u32 p) { pointer(TEXCOORD + cx().client_unit, n, t, s, p, false); }
static void win_glFogCoordPointerEXT(u32 t, u32 s, u32 p) { pointer(FOG_COORD, 1, t, s, p, false); }
static void win_glVertexAttribPointerARB(u32 i, u32 n, u32 t, u32 normalized, u32 s, u32 p) { pointer(i, n, t, s, p, normalized & 255); }
static void client(u32 what, bool v) {
    Context &x = cx();
    switch (what) {
    case GL_VERTEX_ARRAY: x.array[POSITION].on = v; break; case GL_NORMAL_ARRAY: x.array[NORMAL].on = v; break; case GL_COLOR_ARRAY: x.array[COLOR].on = v; break;
    case GL_TEXTURE_COORD_ARRAY: x.array[TEXCOORD + x.client_unit].on = v; break; case GL_FOG_COORDINATE_ARRAY: x.array[FOG_COORD].on = v; break; case GL_SECONDARY_COLOR_ARRAY: x.array[SECONDARY].on = v; break;
    default: note("glEnableClientState %x is not made", what);
    }
}
static void win_glEnableClientState(u32 w) { client(w, true); }
static void win_glDisableClientState(u32 w) { client(w, false); }
static void win_glEnableVertexAttribArrayARB(u32 i) { cx().array[i & 15].on = true; }
static void win_glDisableVertexAttribArrayARB(u32 i) { cx().array[i & 15].on = false; }
static void win_glClientActiveTextureARB(u32 t) { cx().client_unit = (t - 0x84c0) & 7; }
static void win_glDrawArrays(u32 mode, u32 first, u32 count) {
    TURN;
    if (!count) return;
    if (mode == 2 || mode >= 6) {       // these become a list of indices
        std::vector<u32> i(count);
        for (u32 n = 0; n < count; n++) i[n] = first + n;
        if (mode != 8) { draw_arrays(cx(), mode, first, first + count - 1, i.data(), count); return; }
    }
    draw_arrays(cx(), mode, first, first + count - 1, nullptr, count);
}
static void win_glDrawElements(u32 mode, u32 count, u32 type, u32 p) {
    TURN;
    Context &x = cx();
    if (x.elements) { auto b = buffers.find(x.elements); if (b == buffers.end()) return; p += b->second.first; }
    if (!count || !p) return;
    static std::vector<u32> i;
    i.resize(count);
    if (type == 0x1403) for (u32 n = 0; n < count; n++) i[n] = at<u16>(p)[n];
    else if (type == 0x1401) for (u32 n = 0; n < count; n++) i[n] = at<u8>(p)[n];
    else std::memcpy(i.data(), at(p), count * 4);
    auto r = std::minmax_element(i.begin(), i.end());
    draw_arrays(x, mode, *r.first, *r.second, i.data(), count);
}
static void win_glLockArraysEXT(u32, u32) {}
static void win_glUnlockArraysEXT() {}

static void win_glGenBuffersARB(u32 n, u32 *out) { TURN; while (n--) { *out++ = next_name; buffers[next_name++] = {0, 0}; } }
static void win_glDeleteBuffersARB(u32 n, const u32 *in) { TURN; for (; n--; in++) { auto b = buffers.find(*in); if (b != buffers.end()) { if (b->second.first) guest_free(b->second.first); buffers.erase(b); } } }
static void win_glBindBufferARB(u32 t, u32 b) { (t == GL_ELEMENT_ARRAY_BUFFER ? cx().elements : cx().buffer) = b; }
static u32 win_glIsBufferARB(u32 b) { TURN; return buffers.count(b); }
static std::pair<u32, u32> &buffer_of(u32 t) { return buffers[t == GL_ELEMENT_ARRAY_BUFFER ? cx().elements : cx().buffer]; }
static void win_glBufferDataARB(u32 t, u32 size, const void *p, u32) { TURN; auto &b = buffer_of(t); if (b.first) guest_free(b.first); b = {guest_alloc(size ? size : 1), size}; if (p) std::memcpy(at(b.first), p, size); }
static void win_glBufferSubDataARB(u32 t, u32 offset, u32 size, const void *p) { TURN; auto &b = buffer_of(t); if (b.first && u64(offset) + size <= b.second) std::memcpy(at(b.first + offset), p, size); }
static void win_glGetBufferSubDataARB(u32 t, u32 offset, u32 size, void *p) { TURN; auto &b = buffer_of(t); if (b.first && u64(offset) + size <= b.second) std::memcpy(p, at(b.first + offset), size); }
static u32 win_glMapBufferARB(u32 t, u32) { TURN; return buffer_of(t).first; }
static u32 win_glUnmapBufferARB(u32) { return 1; }
static void win_glGetBufferPointervARB(u32 t, u32, u32 *out) { TURN; *out = buffer_of(t).first; }
static void win_glGetBufferParameterivARB(u32 t, u32 what, i32 *out) { TURN; *out = what == GL_BUFFER_SIZE ? i32(buffer_of(t).second) : 0; }

// ---- Textures
static std::shared_ptr<Texture> &bound_texture(u32 target) { Context &x = cx(); TextureUnit &u = x.unit[std::min<u32>(x.s.unit, UNITS - 1)]; return target == GL_TEXTURE_2D ? u.d2 : target == GL_TEXTURE_1D ? u.d1 : u.cube; }
static void win_glActiveTextureARB(u32 t) { cx().s.unit = t - 0x84c0; }
static std::set<u32> free_names;        // the game has lists by the number of the texture, for numbers up to 5000: they must be used again
static void win_glGenTextures(u32 n, u32 *out) {
    TURN;
    for (; n--; out++) {
        if (free_names.empty()) { *out = next_texture++; continue; }
        *out = *free_names.begin(); free_names.erase(free_names.begin());
    }
}
static void win_glDeleteTextures(u32 n, const u32 *in) {
    TURN;
    for (; n--; in++) {
        if (*in && *in < next_texture) free_names.insert(*in);
        auto t = textures.find(*in);
        if (t == textures.end()) continue;
        for (auto &c : contexts) if (c) for (TextureUnit &u : c->unit) { if (u.d1 == t->second) u.d1 = texture_zero[0]; if (u.d2 == t->second) u.d2 = texture_zero[0]; if (u.cube == t->second) u.cube = texture_zero[1]; }
        textures.erase(t);
    }
}
static u32 win_glIsTexture(u32 t) { TURN; return textures.count(t); }
static void win_glBindTexture(u32 target, u32 name) {
    TURN;
    if (target != GL_TEXTURE_1D && target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) return;
    if (!name) { bound_texture(target) = texture_zero[target == GL_TEXTURE_CUBE_MAP]; return; }
    auto &t = textures[name];
    if (!t) { t = std::make_shared<Texture>(); t->cube = target == GL_TEXTURE_CUBE_MAP; next_texture = std::max(next_texture, name + 1); }
    bound_texture(target) = t;
}
static void win_glTexParameteri(u32 target, u32 what, i32 v) {
    TURN;
    if (target != GL_TEXTURE_1D && target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP) return;
    Texture &t = *bound_texture(target);
    u32 *p = what == GL_TEXTURE_MIN_FILTER ? &t.min : what == GL_TEXTURE_MAG_FILTER ? &t.mag : what == GL_TEXTURE_WRAP_S ? &t.wrap_s : what == GL_TEXTURE_WRAP_T ? &t.wrap_t
           : what == GL_TEXTURE_WRAP_R ? &t.wrap_r : what == GL_TEXTURE_MAX_ANISOTROPY_EXT ? &t.anisotropy : nullptr;
    if (p) { if (*p != u32(v)) { *p = u32(v); t.sampler = t.sampler_flat = nullptr; if (what == GL_TEXTURE_MAG_FILTER) t.changed = true; } }
    else if (what == GL_GENERATE_MIPMAP) t.make_levels = v != 0;
}
static void win_glTexEnvi(u32 target, u32 what, i32 v) {
    if (target != GL_TEXTURE_ENV) return;
    Context &x = cx();
    TextureUnit &u = x.unit[std::min<u32>(x.s.unit, UNITS - 1)];
    const u32 n = u32(v);
    if (what == GL_TEXTURE_ENV_MODE) u.mode = n;
    else if (what == GL_COMBINE_RGB) u.rgb = n;
    else if (what == GL_COMBINE_ALPHA) u.alpha = n;
    else if (what >= GL_SOURCE0_RGB && what <= GL_SOURCE2_RGB) u.source_rgb[what - GL_SOURCE0_RGB] = n;
    else if (what >= GL_SOURCE0_ALPHA && what <= GL_SOURCE2_ALPHA) u.source_alpha[what - GL_SOURCE0_ALPHA] = n;
    else if (what >= GL_OPERAND0_RGB && what <= GL_OPERAND2_RGB) u.operand_rgb[what - GL_OPERAND0_RGB] = n;
    else if (what >= GL_OPERAND0_ALPHA && what <= GL_OPERAND2_ALPHA) u.operand_alpha[what - GL_OPERAND0_ALPHA] = n;
    else if (what == GL_RGB_SCALE) u.scale_rgb = n;
    else if (what == GL_ALPHA_SCALE) u.scale_alpha = n;
    else note("glTexEnv %x is not made", what);
}
static void win_glTexGeni(u32 c, u32 what, i32 v) { Context &x = cx(); if (what == GL_TEXTURE_GEN_MODE && x.s.unit < UNITS) x.unit[x.s.unit].generate[(c - GL_S) & 3] = u32(v); }

enum Base { LUMINANCE, LUMINANCE_ALPHA, RGB, RGBA, ALPHA, INTENSITY };
static Base base_of(u32 f) {
    switch (f) {
    case 1: case 0x1909: case 0x803f: case 0x8040: case 0x8041: case 0x8042: return LUMINANCE;
    case 2: case 0x190a: case 0x8043: case 0x8044: case 0x8045: case 0x8046: case 0x8047: case 0x8048: return LUMINANCE_ALPHA;
    case 3: case 0x1907: case 0x80e0: case 0x2a10: case 0x804f: case 0x8050: case 0x8051: case 0x8052: case 0x8053: case 0x8054: case 0x83f0: case 0x84ed: return RGB;
    case 0x1906: case 0x803b: case 0x803c: case 0x803d: case 0x803e: return ALPHA;
    case 0x8049: case 0x804a: case 0x804b: case 0x804c: case 0x804d: return INTENSITY;
    default: return RGBA;
    }
}
static void store(Texture::Level &l, Base base, u32 x, u32 y, u32 w, u32 h, u32 format, u32 type, const u8 *p) {
    const u32 parts = format == GL_RGB || format == GL_BGR ? 3 : format == GL_RGBA || format == GL_BGRA ? 4 : format == GL_LUMINANCE_ALPHA ? 2 : 1;
    const bool packed = type >= 0x8032;
    const u32 bytes = packed ? (type == GL_UNSIGNED_INT_8_8_8_8 || type == GL_UNSIGNED_INT_8_8_8_8_REV ? 4 : 2) : parts;
    if (!packed && type != GL_UNSIGNED_BYTE) { note("texture data of type %x", type); return; }
    const u32 row = ((unpack_row ? unpack_row : w) * bytes + unpack_align - 1) / unpack_align * unpack_align;
    p += unpack_skip_rows * row + unpack_skip_pixels * bytes;
    for (u32 j = 0; j < h; j++, p += row) {
        u8 *to = &l.data[((y + j) * l.width + x) * 4];
        const u8 *from = p;
        if (format == GL_RGBA && type == GL_UNSIGNED_BYTE && base == RGBA) { std::memcpy(to, from, w * 4); continue; }
        for (u32 i = 0; i < w; i++, from += bytes, to += 4) {
            u8 c[4] = {0, 0, 0, 255};
            if (packed) {
                u32 v = bytes == 4 ? *reinterpret_cast<const u32 *>(from) : *reinterpret_cast<const u16 *>(from);
                auto part = [&](int shift, int bits) { u32 most = (1u << bits) - 1; return u8(((v >> shift & most) * 255 + most / 2) / most); };
                switch (type) {
                case GL_UNSIGNED_SHORT_5_6_5: c[0] = part(11, 5); c[1] = part(5, 6); c[2] = part(0, 5); break;
                case GL_UNSIGNED_SHORT_5_6_5_REV: c[2] = part(11, 5); c[1] = part(5, 6); c[0] = part(0, 5); break;
                case GL_UNSIGNED_SHORT_4_4_4_4: c[0] = part(12, 4); c[1] = part(8, 4); c[2] = part(4, 4); c[3] = part(0, 4); break;
                case GL_UNSIGNED_SHORT_4_4_4_4_REV: c[3] = part(12, 4); c[2] = part(8, 4); c[1] = part(4, 4); c[0] = part(0, 4); break;
                case GL_UNSIGNED_SHORT_5_5_5_1: c[0] = part(11, 5); c[1] = part(6, 5); c[2] = part(1, 5); c[3] = part(0, 1); break;
                case GL_UNSIGNED_SHORT_1_5_5_5_REV: c[3] = part(15, 1); c[2] = part(10, 5); c[1] = part(5, 5); c[0] = part(0, 5); break;
                case GL_UNSIGNED_INT_8_8_8_8: c[0] = part(24, 8); c[1] = part(16, 8); c[2] = part(8, 8); c[3] = part(0, 8); break;
                default: c[3] = part(24, 8); c[2] = part(16, 8); c[1] = part(8, 8); c[0] = part(0, 8);
                }
            } else switch (format) {
                case GL_LUMINANCE: c[0] = c[1] = c[2] = from[0]; break;
                case GL_LUMINANCE_ALPHA: c[0] = c[1] = c[2] = from[0]; c[3] = from[1]; break;
                case GL_ALPHA: c[3] = from[0]; break;
                case GL_RED: c[0] = from[0]; break;
                default: for (u32 n = 0; n < parts; n++) c[n] = from[n];
            }
            if (format == GL_BGR || format == GL_BGRA) std::swap(c[0], c[2]);
            switch (base) {
            case LUMINANCE: c[1] = c[2] = c[0]; c[3] = 255; break;
            case LUMINANCE_ALPHA: c[1] = c[2] = c[0]; break;
            case RGB: c[3] = 255; break;
            case ALPHA: c[0] = c[1] = c[2] = 255; break;
            case INTENSITY: c[1] = c[2] = c[3] = c[0]; break;
            default: break;
            }
            std::memcpy(to, c, 4);
        }
    }
}
static void define(Texture &t, u32 face, u32 n, u32 w, u32 h, VkFormat format, bool opaque) {
    Texture::Level &l = t.level[face][n];
    l.width = w; l.height = h; l.format = format; l.opaque = opaque; l.changed = true; l.given = false; t.changed = true;
    l.data.assign(level_bytes(l), 0);
}
static void win_glTexImage2D(u32 target, u32 n, u32 inside, u32 w, u32 h, u32, u32 format, u32 type, const u8 *p) {
    TURN;
    if (n > 14 || target == GL_PROXY_TEXTURE_2D) return;
    if (inside == GL_DEPTH_COMPONENT || (inside >= 0x81a5 && inside <= 0x81a7)) { note("depth textures are not made"); return; }
    Texture &t = *bound_texture(target);
    const Base base = base_of(inside);
    t.base = base;
    define(t, face_of(target), n, w, h, VK_FORMAT_R8G8B8A8_UNORM, base == RGB || base == LUMINANCE);
    if (!n) t.scale_x = t.scale_y = 1;
    if (p && w && h) { store(t.level[face_of(target)][n], base, 0, 0, w, h, format, type, p); t.level[face_of(target)][n].given = true; }
}
static void win_glTexImage1D(u32 target, u32 n, u32 inside, u32 w, u32, u32 format, u32 type, const u8 *p) { if (target == GL_TEXTURE_1D) win_glTexImage2D(target, n, inside, w, 1, 0, format, type, p); }
static void win_glTexSubImage2D(u32 target, u32 n, u32 x, u32 y, u32 w, u32 h, u32 format, u32 type, const u8 *p) {
    TURN;
    if (n > 14 || !p) return;
    Texture &t = *bound_texture(target);
    Texture::Level &l = t.level[face_of(target)][n];
    if (l.format != VK_FORMAT_R8G8B8A8_UNORM || u64(x) + w > l.width || u64(y) + h > l.height) { cx().error = GL_INVALID_VALUE; return; }
    if (l.data.empty()) l.data.assign(level_bytes(l), 0);
    store(l, Base(t.base), x, y, w, h, format, type, p);
    l.changed = l.given = t.changed = true;
    if (!n) t.scale_x = t.scale_y = 1;
}
static void win_glCompressedTexImage2DARB(u32 target, u32 n, u32 inside, u32 w, u32 h, u32, u32 size, const void *p) {
    TURN;
    if (n > 14) return;
    VkFormat f = inside == 0x83f0 ? VK_FORMAT_BC1_RGB_UNORM_BLOCK : inside == 0x83f1 ? VK_FORMAT_BC1_RGBA_UNORM_BLOCK : inside == 0x83f2 ? VK_FORMAT_BC2_UNORM_BLOCK : VK_FORMAT_BC3_UNORM_BLOCK;
    Texture &t = *bound_texture(target);
    define(t, face_of(target), n, w, h, f, false);
    t.level[face_of(target)][n].given = true;
    if (!n) t.scale_x = t.scale_y = 1;
    auto &d = t.level[face_of(target)][n].data;
    if (p) std::memcpy(d.data(), p, std::min<size_t>(size, d.size()));
}
static void win_glGetCompressedTexImageARB(u32 target, u32 n, void *out) { TURN; auto &d = bound_texture(target)->level[face_of(target)][n].data; if (!d.empty()) std::memcpy(out, d.data(), d.size()); }
static u32 win_gluBuild2DMipmaps(u32 t, i32 inside, i32 w, i32 h, u32 format, u32 type, const u8 *p) {
    TURN;
    win_glTexImage2D(t, 0, u32(inside), u32(w), u32(h), 0, format, type, p);
    bound_texture(t)->make_levels = true;
    return 0;
}
static void copy_target(Target &s, u32 target, u32 n, i32 tx, i32 ty, i32 x, i32 y, i32 w, i32 h) {
    Texture &t = *bound_texture(target);
    Texture::Level &l = t.level[face_of(target)][n];
    // The copy keeps all the pixels that the screen has, or what is drawn with it would lose its sharpness
    const bool whole = !n && !t.cube && !l.given;
    if (const float sx = whole ? s.scale_x : 1, sy = whole ? s.scale_y : 1; t.scale_x != sx || t.scale_y != sy) { t.scale_x = sx; t.scale_y = sy; t.changed = true; }
    if (!prepare(t) || n >= t.image.levels) return;
    // Only what is on the screen
    if (x < 0) { tx -= x; w += x; x = 0; }
    if (y < 0) { ty -= y; h += y; y = 0; }
    w = std::min({w, i32(s.game_width) - x, i32(l.width) - tx}); h = std::min({h, i32(s.game_height) - y, i32(l.height) - ty});
    if (w <= 0 || h <= 0) return;
    blend_samples(s);
    VkCommandBuffer b = commands();
    barrier(b, s.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(b, t.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, n, 1);
    VkImageBlit r{};        // the first row of OpenGL is the lowest
    r.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, n, face_of(target), 1};
    auto real_x = [&](i32 v) { return std::min(i32(float(v) * s.scale_x + 0.5f), i32(s.width)); };
    auto real_y = [&](i32 v) { return std::max(i32(s.height) - i32(float(v) * s.scale_y + 0.5f), 0); };
    auto to_x = [&](i32 v) { return std::min(i32(float(v) * t.scale_x + 0.5f), i32(t.image.width >> n)); };
    auto to_y = [&](i32 v) { return std::min(i32(float(v) * t.scale_y + 0.5f), i32(t.image.height >> n)); };
    r.srcOffsets[0] = {real_x(x), real_y(y), 0}; r.srcOffsets[1] = {real_x(x + w), real_y(y + h), 1};
    r.dstOffsets[0] = {to_x(tx), to_y(ty), 0}; r.dstOffsets[1] = {to_x(tx + w), to_y(ty + h), 1};
    const bool same = r.srcOffsets[1].x - r.srcOffsets[0].x == r.dstOffsets[1].x - r.dstOffsets[0].x && r.srcOffsets[0].y - r.srcOffsets[1].y == r.dstOffsets[1].y - r.dstOffsets[0].y;
    vkCmdBlitImage(b, s.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r, same ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    barrier(b, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, n, 1);
    barrier(b, s.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    l.data.clear();
}
static void copy_screen(u32 target, u32 n, i32 tx, i32 ty, i32 x, i32 y, i32 w, i32 h) {
    if (target != GL_TEXTURE_2D && !face_of(target) && target != 0x8515) return;
    if (!soft_shadows_now && rays_waiting()) rays_started = {"copy"};
    scene_done(cx());
    if (Target *s = target_now(cx())) copy_target(*s, target, n, tx, ty, x, y, w, h);
}
static void win_glCopyTexImage2D(u32 target, u32 n, u32 inside, i32 x, i32 y, u32 w, u32 h, u32) {
    TURN;
    if (n > 14) return;
    if (inside == GL_DEPTH_COMPONENT) { note("depth textures are not made"); return; }
    Texture &t = *bound_texture(target);
    Texture::Level &l = t.level[face_of(target)][n];
    const Base base = base_of(inside);
    t.base = base;
    if (l.width != w || l.height != h || l.format != VK_FORMAT_R8G8B8A8_UNORM || l.opaque != (base == RGB)) define(t, face_of(target), n, w, h, VK_FORMAT_R8G8B8A8_UNORM, base == RGB);
    copy_screen(target, n, 0, 0, x, y, i32(w), i32(h));
}
static void win_glCopyTexSubImage2D(u32 target, u32 n, i32 tx, i32 ty, i32 x, i32 y, i32 w, i32 h) { TURN; if (n <= 14) copy_screen(target, n, tx, ty, x, y, w, h); }
// The game as it was seen last, without its interface: behind the menus. Kept a few times in a second, not in every picture
static std::shared_ptr<Texture> play;
void play_keep() {
    TURN;
    static u32 last;
    const u32 t = SDL_GetTicks();
    if (!now || !now->window || now->pbuffer || (play && t - last < 100)) return;
    Target *s = target_now(*now);
    if (!s) return;
    last = t;
    if (!play) { play = std::make_shared<Texture>(); play->base = RGB; }
    if (Texture::Level &l = play->level[0][0]; l.width != s->game_width || l.height != s->game_height) define(*play, 0, 0, s->game_width, s->game_height, VK_FORMAT_R8G8B8A8_UNORM, true);
    const auto old = bound_texture(GL_TEXTURE_2D);
    bound_texture(GL_TEXTURE_2D) = play;
    copy_screen(GL_TEXTURE_2D, 0, 0, 0, 0, 0, i32(s->game_width), i32(s->game_height));
    bound_texture(GL_TEXTURE_2D) = old;
}
void play_forget() { TURN; play.reset(); }
void play_show() {              // on the whole screen, dark and not sharp
    TURN;
    if (!now || !now->window || now->pbuffer || !play || play->level[0][0].width != target_of(now->window)->game_width) return;
    Context &x = *now;
    Target &t = *target_of(x.window);
    const State state = x.s;
    const float zoom = t.zoom, high = float(t.game_height);
    const TextureUnit unit = x.unit[0];
    std::vector<Vertex> waiting;
    std::swap(waiting, x.vertices);
    x.modelview.emplace_back(); x.projection.emplace_back(); x.texture[0].emplace_back();
    x.s = State(); x.s.viewport[2] = i32(t.game_width); x.s.viewport[3] = i32(t.game_height); x.s.on.blend = true; x.s.color.source = 0x302; x.s.color.destination = 0x303; x.s.depth.write = false; t.zoom = 1;
    x.unit[0] = TextureUnit(); x.unit[0].d1 = texture_zero[0]; x.unit[0].cube = texture_zero[1]; x.unit[0].d2 = play;
    x.changed = true;
    auto sheet = [&](float dx, float dy, const float (&c)[4]) {
        std::vector<Vertex> v(4);
        for (int i = 0; i < 4; i++) {
            const float a = i == 1 || i == 2, b = i > 1;
            Vertex &p = v[size_t(i)]; std::memset(&p, 0, sizeof p);
            p.v[0][0] = a * 2 - 1; p.v[0][1] = b * 2 - 1; p.v[0][3] = 1; p.v[1][2] = 1; std::memcpy(p.v[2], c, 16); p.v[3][0] = a + dx; p.v[3][1] = b + dy; p.v[3][3] = 1;
        }
        draw_vertices(x, GL_QUADS, v);
    };
    x.s.on.d2[0] = true;
    for (int i = 0; i < 20; i++) {          // the mean of twenty copies around their place
        const float a = float(i) * 2.399963f, away = std::sqrt(float(i) / 20) * 0.007f;
        sheet(std::cos(a) * away * high / float(t.game_width), std::sin(a) * away, {1, 1, 1, 1 / float(i + 1)});
    }
    x.s.on.d2[0] = false; x.changed = true;
    sheet(0, 0, {0.012f, 0.022f, 0.040f, 0.55f});
    x.s = state; x.unit[0] = unit; t.zoom = zoom; x.modelview.pop_back(); x.projection.pop_back(); x.texture[0].pop_back(); x.changed = true;
    std::swap(waiting, x.vertices);
}
static void win_glPixelStorei(u32 what, u32 v) {
    switch (what) {
    case GL_UNPACK_ALIGNMENT: unpack_align = v; break; case GL_UNPACK_ROW_LENGTH: unpack_row = v; break; case GL_UNPACK_SKIP_ROWS: unpack_skip_rows = v; break;
    case GL_UNPACK_SKIP_PIXELS: unpack_skip_pixels = v; break; case GL_PACK_ALIGNMENT: pack_align = v; break;
    default: break;
    }
}

// ---- The screen
static void win_glClear(u32 what) {
    TURN;
    Context &x = cx();
    relieve();
    Target *on = target_now(x);
    if (!on) return;
    Target &t = *on;
    const State &s = x.s;
    VkClearAttachment a[2]; u32 n = 0;
    const bool *m = s.color.mask;
    const bool all = m[0] && m[1] && m[2] && m[3];
    if (what & GL_COLOR_BUFFER_BIT && all) { a[n] = {VK_IMAGE_ASPECT_COLOR_BIT, 0, {}}; std::memcpy(a[n++].clearValue.color.float32, s.color.clear, 16); }
    VkImageAspectFlags d = (what & GL_DEPTH_BUFFER_BIT && s.depth.write ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT) : 0u) | (what & GL_STENCIL_BUFFER_BIT && s.stencil.face[0].write & 255 ? VkImageAspectFlags(VK_IMAGE_ASPECT_STENCIL_BIT) : 0u);
    if (d) { a[n] = {d, 0, {}}; a[n++].clearValue.depthStencil = {s.depth.clear, s.stencil.clear & 255}; }
    VkClearRect r{{{0, 0}, {t.width, t.height}}, 0, 1};
    if (n) vkCmdClearAttachments(drawing(t), n, a, 1, &r);
    if (what & GL_COLOR_BUFFER_BIT && !all && (m[0] || m[1] || m[2] || m[3])) {     // some of the colours: a rectangle
        const State old = x.s;
        x.s.on = Enables();
        x.s.polygon = PolygonState();
        x.s.viewport[0] = x.s.viewport[1] = 0; x.s.viewport[2] = i32(t.game_width); x.s.viewport[3] = i32(t.game_height);
        x.modelview.emplace_back(); x.projection.emplace_back(); x.changed = true;
        std::vector<Vertex> v(4);
        for (int i = 0; i < 4; i++) { v[i] = {}; v[i].v[0][0] = i == 1 || i == 2 ? 1.0f : -1.0f; v[i].v[0][1] = i >= 2 ? 1.0f : -1.0f; v[i].v[0][3] = 1; std::memcpy(v[i].v[2], s.color.clear, 16); }
        draw_vertices(x, GL_QUADS, v);
        x.modelview.pop_back(); x.projection.pop_back(); x.s = old; x.changed = true;
    }
}
static void win_glReadPixels(i32 x, i32 y, i32 w, i32 h, u32 format, u32 type, u8 *out) {
    TURN;
    Context &c = cx();
    const u32 parts = format == GL_RGB || format == GL_BGR ? 3 : format == GL_RGBA || format == GL_BGRA ? 4 : 0;
    Target *from_here = target_now(c);
    if (!from_here || w <= 0 || h <= 0) return;
    if (!parts || type != GL_UNSIGNED_BYTE) { note("glReadPixels of %x %x is not made", format, type); return; }
    scene_done(c);
    Target &t = *from_here;
    blend_samples(t);
    const u32 row = (u32(w) * parts + pack_align - 1) / pack_align * pack_align;
    const u32 width = t.game_width, height = t.game_height;
    Slice s = stream(width * height * 4, 16);
    Image small = image_create(width, height, 1, false, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    VkCommandBuffer b = commands();
    barrier(b, t.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(b, small, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit z{};
    z.srcSubresource = z.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    z.srcOffsets[1] = {i32(t.width), i32(t.height), 1}; z.dstOffsets[1] = {i32(width), i32(height), 1};
    vkCmdBlitImage(b, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, small.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &z, width == t.width ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    barrier(b, small, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy r{s.offset, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {width, height, 1}};
    vkCmdCopyImageToBuffer(b, small.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.buffer, 1, &r);
    barrier(b, t.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    image_drop(small);
    flush(true);
    const u8 *p = static_cast<const u8 *>(s.p);
    const bool turn_colors = format == GL_BGR || format == GL_BGRA;
    for (i32 j = 0; j < h; j++) for (i32 i = 0; i < w; i++) {
        const i32 sx = x + i, sy = i32(height) - 1 - (y + j);
        if (sx < 0 || sy < 0 || sx >= i32(width) || sy >= i32(height)) continue;
        const u8 *from = p + (u32(sy) * width + u32(sx)) * 4; u8 *to = out + u32(j) * row + u32(i) * parts;
        to[0] = from[turn_colors ? 2 : 0]; to[1] = from[1]; to[2] = from[turn_colors ? 0 : 2]; if (parts == 4) to[3] = from[3];
    }
}
static void win_glFinish() {}
static void win_glFlush() {}
static void win_glDrawBuffer(u32) {}

// ---- Questions
static u32 win_glGetError() { u32 e = cx().error; cx().error = 0; return e; }
static int numbers(u32 what, float *v) {
    const Context &x = cx();
    auto one = [&](double n) { v[0] = float(n); return 1; };
    auto matrix = [&](const std::vector<Matrix> &m) { std::memcpy(v, m.back().m, 64); return 16; };
    switch (what) {
    case GL_MODELVIEW_MATRIX: return matrix(x.modelview); case GL_PROJECTION_MATRIX: return matrix(x.projection); case GL_TEXTURE_MATRIX: return matrix(x.texture[std::min<u32>(x.s.unit, UNITS - 1)]);
    case GL_VIEWPORT: for (int i = 0; i < 4; i++) v[i] = float(x.s.viewport[i]); return 4;
    case GL_COLOR_CLEAR_VALUE: std::memcpy(v, x.s.color.clear, 16); return 4;
    case GL_CURRENT_COLOR: std::memcpy(v, x.current[COLOR], 16); return 4;
    case GL_FOG_COLOR: std::memcpy(v, x.s.fog.color, 16); return 4;
    case GL_FOG_START: return one(x.s.fog.start); case GL_FOG_END: return one(x.s.fog.end); case GL_FOG_DENSITY: return one(x.s.fog.density); case GL_FOG_MODE: return one(x.s.fog.mode);
    case GL_COLOR_WRITEMASK: for (int i = 0; i < 4; i++) v[i] = x.s.color.mask[i]; return 4;
    case GL_MATRIX_MODE: return one(x.s.matrix_mode);
    case GL_MAX_TEXTURE_UNITS: case GL_MAX_TEXTURE_COORDS: case GL_MAX_TEXTURE_IMAGE_UNITS: return one(UNITS);
    case GL_MAX_TEXTURE_SIZE: case GL_MAX_CUBE_MAP_TEXTURE_SIZE: return one(std::min(gpu.properties.limits.maxImageDimension2D, 16384u));
    case GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT: return one(gpu.features.samplerAnisotropy ? gpu.properties.limits.maxSamplerAnisotropy : 1);
    case GL_MAX_LIGHTS: return one(LIGHTS);
    case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: case GL_STENCIL_BITS: return one(8);
    case GL_DEPTH_BITS: return one(24);
    case GL_ACTIVE_TEXTURE: return one(0x84c0 + x.s.unit);
    case GL_DEPTH_FUNC: return one(x.s.depth.func); case GL_DEPTH_WRITEMASK: return one(x.s.depth.write);
    case GL_BLEND_SRC: return one(x.s.color.source); case GL_BLEND_DST: return one(x.s.color.destination);
    case GL_ALPHA_TEST_FUNC: return one(x.s.color.alpha_func); case GL_ALPHA_TEST_REF: return one(x.s.color.alpha_ref);
    case GL_CULL_FACE_MODE: return one(x.s.polygon.cull); case GL_FRONT_FACE: return one(x.s.polygon.front);
    case GL_LINE_WIDTH: return one(x.s.line); case GL_POINT_SIZE: return one(x.s.point);
    case 0x864b: return one(-1);        // where the last vertex program has an error
    case GL_ARRAY_BUFFER_BINDING: return one(x.buffer); case GL_ELEMENT_ARRAY_BUFFER_BINDING: return one(x.elements);
    case GL_MAX_MODELVIEW_STACK_DEPTH: case GL_MAX_PROJECTION_STACK_DEPTH: case GL_MAX_TEXTURE_STACK_DEPTH: return one(64);
    case GL_NUM_COMPRESSED_TEXTURE_FORMATS: return one(4);
    case GL_COMPRESSED_TEXTURE_FORMATS: for (int i = 0; i < 4; i++) v[i] = float(0x83f0 + i); return 4;
    default: note("glGet %x has no answer", what); return one(0);
    }
}
static void win_glGetFloatv(u32 what, float *out) { float v[16]; int n = numbers(what, v); std::memcpy(out, v, size_t(n) * 4); }
static void win_glGetIntegerv(u32 what, i32 *out) { float v[16]; int n = numbers(what, v); for (int i = 0; i < n; i++) out[i] = i32(v[i]); }

// ---- Vertex programs
static void win_glGenProgramsARB(u32 n, u32 *out) { TURN; while (n--) *out++ = next_name++; }
static void win_glDeleteProgramsARB(u32 n, const u32 *in) {
    TURN;
    for (; n--; in++) { auto p = programs.find(*in); if (p == programs.end()) continue; for (auto &c : contexts) if (c && c->program == p->second) c->program = nullptr; bound.program = nullptr; programs.erase(p); }
}
static u32 win_glIsProgramARB(u32 p) { TURN; return programs.count(p); }
static void win_glBindProgramARB(u32 target, u32 name) {
    TURN;
    if (target != GL_VERTEX_PROGRAM_ARB) return;
    if (!name) { cx().program = nullptr; return; }
    auto &p = programs[name];
    if (!p) p = std::make_shared<Program>();
    cx().program = p;
}
static void win_glProgramStringARB(u32 target, u32, u32 size, const char *p) {
    TURN;
    if (target != GL_VERTEX_PROGRAM_ARB || !cx().program) return;
    cx().program->text.assign(p, strnlen(p, size)); cx().program->changed = true;
}
static void win_glGetProgramStringARB(u32, u32, char *out) { TURN; if (cx().program) std::memcpy(out, cx().program->text.data(), cx().program->text.size()); }
static void win_glGetProgramivARB(u32, u32 what, i32 *out) {
    TURN;
    switch (what) {
    case GL_PROGRAM_LENGTH_ARB: *out = cx().program ? i32(cx().program->text.size()) : 0; break;
    case GL_PROGRAM_UNDER_NATIVE_LIMITS_ARB: *out = 1; break;
    case GL_PROGRAM_FORMAT_ARB: *out = GL_PROGRAM_FORMAT_ASCII_ARB; break;
    case GL_MAX_PROGRAM_ENV_PARAMETERS_ARB: case GL_MAX_PROGRAM_LOCAL_PARAMETERS_ARB: case GL_MAX_PROGRAM_PARAMETERS_ARB: case GL_MAX_PROGRAM_NATIVE_PARAMETERS_ARB: *out = 96; break;
    case GL_MAX_PROGRAM_ATTRIBS_ARB: case GL_MAX_PROGRAM_NATIVE_ATTRIBS_ARB: *out = 16; break;
    case GL_MAX_PROGRAM_ADDRESS_REGISTERS_ARB: case GL_MAX_PROGRAM_NATIVE_ADDRESS_REGISTERS_ARB: *out = 1; break;
    case GL_MAX_PROGRAM_TEMPORARIES_ARB: case GL_MAX_PROGRAM_NATIVE_TEMPORARIES_ARB: *out = 32; break;
    case GL_MAX_PROGRAM_INSTRUCTIONS_ARB: case GL_MAX_PROGRAM_NATIVE_INSTRUCTIONS_ARB: *out = 1024; break;
    default: *out = 0;
    }
}
template <class T> static void set_environment(u32 i, T a, T b, T c, T d) {
    const float v[4] = {float(a), float(b), float(c), float(d)};
    if (i < 96 && std::memcmp(environment[i], v, 16)) { std::memcpy(environment[i], v, 16); environment_changed = true; }
}
template <class T> static void set_local(u32 i, T a, T b, T c, T d) {
    const float v[4] = {float(a), float(b), float(c), float(d)};
    if (i < 96 && cx().program) { std::memcpy(cx().program->local[i], v, 16); environment_changed = true; }
}
static void win_glProgramEnvParameter4fARB(u32, u32 i, float a, float b, float c, float d) { set_environment(i, a, b, c, d); }
static void win_glProgramEnvParameter4fvARB(u32, u32 i, const float *v) { set_environment(i, v[0], v[1], v[2], v[3]); }
static void win_glProgramEnvParameter4dARB(u32, u32 i, double a, double b, double c, double d) { set_environment(i, a, b, c, d); }
static void win_glProgramEnvParameter4dvARB(u32, u32 i, const double *v) { set_environment(i, v[0], v[1], v[2], v[3]); }
static void win_glProgramLocalParameter4fARB(u32, u32 i, float a, float b, float c, float d) { set_local(i, a, b, c, d); }
static void win_glProgramLocalParameter4fvARB(u32, u32 i, const float *v) { set_local(i, v[0], v[1], v[2], v[3]); }
static void win_glProgramLocalParameter4dARB(u32, u32 i, double a, double b, double c, double d) { set_local(i, a, b, c, d); }
static void win_glProgramLocalParameter4dvARB(u32, u32 i, const double *v) { set_local(i, v[0], v[1], v[2], v[3]); }
static void win_glGetProgramEnvParameterfvARB(u32, u32 i, float *v) { if (i < 96) std::memcpy(v, environment[i], 16); }

// ---- Fragment shaders of ATI
static bool ati_making;
static u32 win_glGenFragmentShadersATI(u32 n) { TURN; u32 first = next_name; next_name += n; return first; }
static void win_glBindFragmentShaderATI(u32 name) {
    TURN;
    std::shared_ptr<Ati> p;
    if (name) { auto &a = ati_shaders[name]; if (!a) a = std::make_shared<Ati>(); p = a; }
    if (cx().ati != p) { cx().ati = p; cx().changed = true; }
}
static void win_glDeleteFragmentShaderATI(u32 name) { TURN; ati_shaders.erase(name); }
static void win_glBeginFragmentShaderATI() { TURN; ati_making = true; if (cx().ati) cx().ati->shader = AtiShader(); }
static void win_glEndFragmentShaderATI() { TURN; ati_making = false; if (cx().ati) cx().ati->serial = ++ati_serial; cx().changed = true; }
static void step(const AtiStep &s) { TURN; if (cx().ati) cx().ati->shader.steps.push_back(s); }
static void win_glPassTexCoordATI(u32 d, u32 from, u32 swizzle) { step({AtiStep::PASS, from, d, 0, swizzle, 0, {}}); }
static void win_glSampleMapATI(u32 d, u32 from, u32 swizzle) { step({AtiStep::SAMPLE, from, d, 0, swizzle, 0, {}}); }
static void win_glColorFragmentOp1ATI(u32 op, u32 d, u32 mask, u32 mod, u32 a, u32 ar, u32 am) { step({AtiStep::COLOR, op, d, mask, mod, 1, {{a, ar, am}, {}, {}}}); }
static void win_glColorFragmentOp2ATI(u32 op, u32 d, u32 mask, u32 mod, u32 a, u32 ar, u32 am, u32 b, u32 br, u32 bm) { step({AtiStep::COLOR, op, d, mask, mod, 2, {{a, ar, am}, {b, br, bm}, {}}}); }
static void win_glColorFragmentOp3ATI(u32 op, u32 d, u32 mask, u32 mod, u32 a, u32 ar, u32 am, u32 b, u32 br, u32 bm, u32 c, u32 cr, u32 cm) { step({AtiStep::COLOR, op, d, mask, mod, 3, {{a, ar, am}, {b, br, bm}, {c, cr, cm}}}); }
static void win_glAlphaFragmentOp1ATI(u32 op, u32 d, u32 mod, u32 a, u32 ar, u32 am) { step({AtiStep::ALPHA, op, d, 0, mod, 1, {{a, ar, am}, {}, {}}}); }
static void win_glAlphaFragmentOp2ATI(u32 op, u32 d, u32 mod, u32 a, u32 ar, u32 am, u32 b, u32 br, u32 bm) { step({AtiStep::ALPHA, op, d, 0, mod, 2, {{a, ar, am}, {b, br, bm}, {}}}); }
static void win_glAlphaFragmentOp3ATI(u32 op, u32 d, u32 mod, u32 a, u32 ar, u32 am, u32 b, u32 br, u32 bm, u32 c, u32 cr, u32 cm) { step({AtiStep::ALPHA, op, d, 0, mod, 3, {{a, ar, am}, {b, br, bm}, {c, cr, cm}}}); }
static void win_glSetFragmentShaderConstantATI(u32 which, const float *v) {
    TURN;
    const u32 i = which - 0x8941;
    if (i > 7) return;
    float c[4];
    for (int n = 0; n < 4; n++) c[n] = std::clamp(v[n], 0.0f, 1.0f);
    if (ati_making && cx().ati) { std::memcpy(cx().ati->shader.constant[i], c, 16); cx().ati->shader.constant_set[i] = true; }
    else std::memcpy(ati_constant[i], c, 16);
    cx().changed = true;
}

// ---- What the game names. The functions that it does not call with these extensions only say so.
static std::set<const char *> ignored_said;
template <class R, class... A> static void ignore(Guest &g, R (*)(A...)) { invoke(g, static_cast<R (*)(A...)>([](A...) -> R { if constexpr (!std::is_void_v<R>) return R(); })); }
#define X(name) struct ignored_##name { static void run(Guest &g) { if (ignored_said.insert(#name).second) note("%s is not made", #name); ignore(g, static_cast<decltype(&::name)>(nullptr)); } };
#include "gl_functions.inc"
#undef X

static const Import made[] = {
    IMPORT(wglCreateContext), IMPORT(wglDeleteContext), IMPORT(wglMakeCurrent), IMPORT(wglShareLists), IMPORT(wglGetCurrentContext), IMPORT(wglGetCurrentDC),
    IMPORT(wglChoosePixelFormatARB), IMPORT(wglGetPixelFormatAttribivARB), IMPORT(wglCreatePbufferARB), IMPORT(wglGetPbufferDCARB), IMPORT(wglReleasePbufferDCARB), IMPORT(wglDestroyPbufferARB),
    IMPORT(wglQueryPbufferARB), IMPORT(wglMakeContextCurrentARB), IMPORT(wglBindTexImageARB), IMPORT(wglReleaseTexImageARB),
    IMPORT(wglSwapIntervalEXT), IMPORT(wglGetSwapIntervalEXT), IMPORT(wglGetExtensionsStringARB), IMPORT(gluErrorString), IMPORT(gluPerspective), IMPORT(gluBuild2DMipmaps),
    IMPORT(glGetString), IMPORT(glEnable), IMPORT(glDisable), IMPORT(glIsEnabled), IMPORT(glPushAttrib), IMPORT(glPopAttrib), IMPORT(glAlphaFunc), IMPORT(glBlendFunc), IMPORT(glColorMask),
    IMPORT(glClearColor), IMPORT(glClearStencil), IMPORT(glClearDepth), IMPORT(glDepthFunc), IMPORT(glDepthMask), IMPORT(glCullFace), IMPORT(glFrontFace), IMPORT(glPolygonMode), IMPORT(glLineWidth),
    IMPORT(glPointSize), IMPORT(glViewport), IMPORT(glActiveStencilFaceEXT), IMPORT(glStencilFunc), IMPORT(glStencilOp), IMPORT(glStencilMask), IMPORT(glFogf), IMPORT(glFogi), IMPORT(glFogfv),
    IMPORT(glLightfv), IMPORT(glLightModelfv), IMPORT(glMaterialfv), IMPORT(glColorMaterial), IMPORT(glMatrixMode), IMPORT(glLoadIdentity), IMPORT(glPushMatrix), IMPORT(glPopMatrix),
    IMPORT(glMultMatrixf), IMPORT(glTranslatef), IMPORT(glScalef), IMPORT(glRotatef), IMPORT(glOrtho), IMPORT(glBegin), IMPORT(glEnd), IMPORT(glVertex3f), IMPORT(glVertex3fv), IMPORT(glVertex4f),
    IMPORT(glColor3f), IMPORT(glColor4f), IMPORT(glColor4fv), IMPORT(glColor4ubv), IMPORT(glSecondaryColor3fvEXT), IMPORT(glNormal3f), IMPORT(glNormal3fv), IMPORT(glFogCoordfEXT), IMPORT(glTexCoord2f),
    IMPORT(glMultiTexCoord2fARB), IMPORT(glMultiTexCoord2fvARB), IMPORT(glMultiTexCoord2iARB), IMPORT(glMultiTexCoord3fARB), IMPORT(glMultiTexCoord3fvARB), IMPORT(glMultiTexCoord4fvARB),
    IMPORT(glVertexAttrib1fARB), IMPORT(glVertexAttrib2fARB), IMPORT(glVertexAttrib3fARB), IMPORT(glVertexAttrib4fARB), IMPORT(glVertexAttrib1fvARB), IMPORT(glVertexAttrib2fvARB),
    IMPORT(glVertexAttrib3fvARB), IMPORT(glVertexAttrib4fvARB), IMPORT(glVertexAttrib4ubvARB), IMPORT(glVertexAttrib4NubvARB), IMPORT(glVertexAttrib4NubARB),
    IMPORT(glVertexPointer), IMPORT(glNormalPointer), IMPORT(glColorPointer), IMPORT(glTexCoordPointer), IMPORT(glFogCoordPointerEXT), IMPORT(glVertexAttribPointerARB), IMPORT(glEnableClientState),
    IMPORT(glDisableClientState), IMPORT(glEnableVertexAttribArrayARB), IMPORT(glDisableVertexAttribArrayARB), IMPORT(glClientActiveTextureARB), IMPORT(glDrawArrays), IMPORT(glDrawElements),
    IMPORT(glLockArraysEXT), IMPORT(glUnlockArraysEXT), IMPORT(glGenBuffersARB), IMPORT(glDeleteBuffersARB), IMPORT(glBindBufferARB), IMPORT(glIsBufferARB), IMPORT(glBufferDataARB),
    IMPORT(glBufferSubDataARB), IMPORT(glGetBufferSubDataARB), IMPORT(glMapBufferARB), IMPORT(glUnmapBufferARB), IMPORT(glGetBufferPointervARB), IMPORT(glGetBufferParameterivARB),
    IMPORT(glActiveTextureARB), IMPORT(glGenTextures), IMPORT(glDeleteTextures), IMPORT(glIsTexture), IMPORT(glBindTexture), IMPORT(glTexParameteri), IMPORT(glTexEnvi), IMPORT(glTexGeni),
    IMPORT(glTexImage1D), IMPORT(glTexImage2D), IMPORT(glTexSubImage2D), IMPORT(glCompressedTexImage2DARB), IMPORT(glGetCompressedTexImageARB), IMPORT(glCopyTexImage2D), IMPORT(glCopyTexSubImage2D),
    IMPORT(glPixelStorei), IMPORT(glClear), IMPORT(glReadPixels), IMPORT(glFinish), IMPORT(glFlush), IMPORT(glDrawBuffer), IMPORT(glGetError), IMPORT(glGetFloatv), IMPORT(glGetIntegerv),
    IMPORT(glGenProgramsARB), IMPORT(glDeleteProgramsARB), IMPORT(glIsProgramARB), IMPORT(glBindProgramARB), IMPORT(glProgramStringARB), IMPORT(glGetProgramStringARB), IMPORT(glGetProgramivARB),
    IMPORT(glProgramEnvParameter4fARB), IMPORT(glProgramEnvParameter4fvARB), IMPORT(glProgramEnvParameter4dARB), IMPORT(glProgramEnvParameter4dvARB), IMPORT(glProgramLocalParameter4fARB),
    IMPORT(glProgramLocalParameter4fvARB), IMPORT(glProgramLocalParameter4dARB), IMPORT(glProgramLocalParameter4dvARB), IMPORT(glGetProgramEnvParameterfvARB),
    IMPORT(glGenFragmentShadersATI), IMPORT(glBindFragmentShaderATI), IMPORT(glDeleteFragmentShaderATI), IMPORT(glBeginFragmentShaderATI), IMPORT(glEndFragmentShaderATI), IMPORT(glPassTexCoordATI),
    IMPORT(glSampleMapATI), IMPORT(glColorFragmentOp1ATI), IMPORT(glColorFragmentOp2ATI), IMPORT(glColorFragmentOp3ATI), IMPORT(glAlphaFragmentOp1ATI), IMPORT(glAlphaFragmentOp2ATI),
    IMPORT(glAlphaFragmentOp3ATI), IMPORT(glSetFragmentShaderConstantATI),
};
static void do_wglGetProcAddress(Guest &g) {
    const std::string name = at<char>(at<u32>(g.esp)[1]);
    bool here = false;
    for (const Import &i : made) here |= name == i.name;
    // The rest of an extension that is made has an address too; the extensions that are not made have none
    const size_t n = name.size();
    if (!here && n > 3 && name.compare(0, 2, "gl") == 0 && name.compare(n - 3, 3, "ARB") == 0) here = true;
    u32 p = here ? import_address(name.c_str()) : 0;
    if (!p) note("wglGetProcAddress: no %s", name.c_str());
    g.eip = *at<u32>(g.esp); g.esp += 8; g.eax = p;
}
static const Import others[] = {
#define X(name) {#name, ignored_##name::run},
#include "gl_functions.inc"
#undef X
};
static const Import first[] = {{"wglGetProcAddress", do_wglGetProcAddress}};
static struct Start {
    Start() {
        if (getenv("KOTOR_OPENGL")) return;
        Table a(others, std::size(others)), b(made, std::size(made)), c(first, 1);
        window_kind = SDL_WINDOW_VULKAN; window_swap = swap; window_closing = closing;
    }
} start;
#endif

// Each of the two has a way for the cards of ATI and one for those of NVIDIA. Here it is always the first, in a function of its own
static void soft_shadows_begin(Guest &g) { soft_shadows_now = true; g.eip = guest_function(0x42d140); }
static void soft_shadows_end(Guest &g) {
    call(guest_function(0x42d250));
    soft_shadows_now = false;
    g.eip = *at<u32>(g.esp); g.esp += 4;
}
static const Replacement soft_shadows[] = { {0x42d1c0, "soft_shadows_begin", soft_shadows_begin}, {0x42d9a0, "soft_shadows_end", soft_shadows_end} };
static Replacements soft_shadows_replaced(soft_shadows, std::size(soft_shadows));
