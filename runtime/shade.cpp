// Shadows and ambient occlusion without ray tracing, for every graphics card. When the solid part of the scene is complete it is drawn
// again, only for how far it is and where it faces, and each thing that moves is drawn as its light sees it. Then the picture gets darker where
// a place is closed in by what is around it, and where something stands in the way of the light.
#ifndef KOTOR_NO_VULKAN
#include "scene.hpp"
#include "shade_shaders.hpp"
#include "shaders.hpp"
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>

namespace {
constexpr int MOST_CASTERS = 16, SIDE = 4;      // SIDE x SIDE of them in the pictures of the lights
constexpr float LARGEST = 4, FARTHEST = 40;     // things larger than this have no shadow (metres, half of them), nor those farther away
constexpr VkFormat NORMAL = VK_FORMAT_R16G16B16A16_SFLOAT, FAR = VK_FORMAT_R32_SFLOAT, DEPTH = VK_FORMAT_D32_SFLOAT, MAP = VK_FORMAT_D16_UNORM, FOUND = VK_FORMAT_R8G8_UNORM;

struct Push { float rows[12], lens[2], kind, holes; };
struct CasterNumbers { float rows[12], light[3], radius, corner[2], strength, reach; };        // as in the shaders
struct Numbers {
    float lens[2], size[2], fog_colour[3], fog_begin, fog_end, slot, soft, radius;
    i32 corner[2], casters, divide, looks, taps, slices, steps;
    CasterNumbers caster[MOST_CASTERS];
};
static_assert(sizeof(Push) == 64 && sizeof(CasterNumbers) == 80 && sizeof(Numbers) == 80 + 80 * MOST_CASTERS);

// ---- Things that are made once
VkRenderPass scene_pass, map_pass, look_pass;
VkDescriptorSetLayout picture_layout, full_layout;
VkPipelineLayout scene_layout, look_layout;
VkPipeline scene_pipeline[2], map_pipeline, look_pipeline, smooth_pipeline;
std::map<u32, VkPipeline> put_pipeline;
VkSampler plain;
Image normals, fars, depth, found, smoothed, copied, things, walls, none;
VkFramebuffer scene_buffer, found_buffer, smoothed_buffer, things_buffer, walls_buffer;

VkShaderModule module_of(const std::string &text, bool vertex) {
    const std::vector<u32> code = compile(text, vertex);
    if (code.empty()) stop("a shader for the shadows could not be made");
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, code.size() * 4, code.data()};
    VkShaderModule m;
    check(vkCreateShaderModule(gpu.device, &c, nullptr, &m), "vkCreateShaderModule");
    return m;
}
// Each pass starts from nothing and leaves its pictures ready to be read
VkRenderPass pass_make(std::initializer_list<VkFormat> colours, VkFormat depth_format, bool keep_depth) {
    std::vector<VkAttachmentDescription> a; std::vector<VkAttachmentReference> r;
    for (VkFormat f : colours) {
        r.push_back({u32(a.size()), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
        a.push_back({0, f, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    }
    VkAttachmentReference d{u32(a.size()), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    if (depth_format) a.push_back({0, depth_format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, keep_depth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VK_IMAGE_LAYOUT_UNDEFINED, keep_depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL});
    VkSubpassDescription s{};
    s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; s.colorAttachmentCount = u32(r.size()); s.pColorAttachments = r.data(); s.pDepthStencilAttachment = depth_format ? &d : nullptr;
    const VkPipelineStageFlags drawing_ = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency w[2] = {{VK_SUBPASS_EXTERNAL, 0, drawing_ | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, drawing_, writes, writes | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, drawing_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, writes, VK_ACCESS_SHADER_READ_BIT, 0}};
    VkRenderPassCreateInfo c{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, u32(a.size()), a.data(), 1, &s, 2, w};
    VkRenderPass p;
    check(vkCreateRenderPass(gpu.device, &c, nullptr, &p), "vkCreateRenderPass");
    return p;
}
struct PipelineWants { VkShaderModule vertex, fragment; VkPipelineLayout layout; VkRenderPass pass; bool mesh = false, cull = false, multiply = false; int colours = 1; VkCompareOp compare = VK_COMPARE_OP_ALWAYS; u32 samples = 1; bool bias = false; };
VkPipeline pipeline_make(const PipelineWants &w) {
    const VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, w.vertex, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, w.fragment, "main", nullptr}};
    const VkVertexInputBindingDescription block{0, sizeof(RayVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription parts[] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RayVertex, at)}, {1, 0, VK_FORMAT_R8G8B8A8_SNORM, offsetof(RayVertex, normal)}, {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RayVertex, uv)}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (w.mesh) { input.vertexBindingDescriptionCount = 1; input.pVertexBindingDescriptions = &block; input.vertexAttributeDescriptionCount = 3; input.pVertexAttributeDescriptions = parts; }
    const VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    const VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.lineWidth = 1; raster.cullMode = w.cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE; raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    if (w.bias) { raster.depthBiasEnable = VK_TRUE; raster.depthBiasConstantFactor = 1; raster.depthBiasSlopeFactor = 1.5f; }
    VkPipelineMultisampleStateCreateInfo many{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; many.rasterizationSamples = VkSampleCountFlagBits(w.samples);
    VkPipelineDepthStencilStateCreateInfo deep{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    deep.depthTestEnable = deep.depthWriteEnable = w.compare != VK_COMPARE_OP_ALWAYS; deep.depthCompareOp = w.compare;
    VkPipelineColorBlendAttachmentState blend[2] = {};
    for (auto &b : blend) { b.colorWriteMask = w.multiply ? 7 : 15; if (w.multiply) { b.blendEnable = VK_TRUE; b.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR; b.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO; b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; } }
    const VkPipelineColorBlendStateCreateInfo colours{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, u32(w.colours), blend, {}};
    const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamics{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dynamic};
    VkGraphicsPipelineCreateInfo c{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    c.stageCount = 2; c.pStages = stages; c.pVertexInputState = &input; c.pInputAssemblyState = &assembly; c.pViewportState = &view; c.pRasterizationState = &raster; c.pMultisampleState = &many;
    c.pDepthStencilState = &deep; c.pColorBlendState = &colours; c.pDynamicState = &dynamics; c.layout = w.layout; c.renderPass = w.pass;
    VkPipeline p;
    check(vkCreateGraphicsPipelines(gpu.device, nullptr, 1, &c, nullptr, &p), "vkCreateGraphicsPipelines");
    return p;
}
VkDescriptorSetLayout set_make(std::vector<VkDescriptorSetLayoutBinding> b) {
    VkDescriptorSetLayoutCreateInfo c{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, u32(b.size()), b.data()};
    VkDescriptorSetLayout l;
    check(vkCreateDescriptorSetLayout(gpu.device, &c, nullptr, &l), "vkCreateDescriptorSetLayout");
    return l;
}
VkShaderModule full_vertex;
void start() {
    if (scene_pass) return;
    scene_pass = pass_make({NORMAL, FAR}, DEPTH, false); map_pass = pass_make({}, MAP, true); look_pass = pass_make({FOUND}, VK_FORMAT_UNDEFINED, false);
    picture_layout = set_make({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}});
    std::vector<VkDescriptorSetLayoutBinding> b{{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    for (u32 i = 1; i <= 6; i++) b.push_back({i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    full_layout = set_make(b);
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &picture_layout, 1, &push};
    check(vkCreatePipelineLayout(gpu.device, &l, nullptr, &scene_layout), "vkCreatePipelineLayout");
    l = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &full_layout, 0, nullptr};
    check(vkCreatePipelineLayout(gpu.device, &l, nullptr, &look_layout), "vkCreatePipelineLayout");
    VkSamplerCreateInfo n{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    n.addressModeU = n.addressModeV = n.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(gpu.device, &n, nullptr, &plain), "vkCreateSampler");

    PipelineWants w{module_of(shade_scene_vertex, true), module_of(shade_scene_fragment, false), scene_layout, scene_pass};
    w.mesh = true; w.colours = 2; w.compare = VK_COMPARE_OP_GREATER_OR_EQUAL;
    scene_pipeline[0] = pipeline_make(w); w.cull = true; scene_pipeline[1] = pipeline_make(w);
    w = {module_of(shade_map_vertex, true), module_of(shade_map_fragment, false), scene_layout, map_pass};
    w.mesh = true; w.colours = 0; w.compare = VK_COMPARE_OP_LESS; w.bias = true;
    map_pipeline = pipeline_make(w);
    full_vertex = module_of(shade_full_vertex, true);
    w = {full_vertex, module_of(std::string(shade_common) + shade_look, false), look_layout, look_pass};
    look_pipeline = pipeline_make(w);
    w.fragment = module_of(std::string(shade_common) + shade_smooth, false);
    smooth_pipeline = pipeline_make(w);

    none = image_create(1, 1, 1, false, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    VkCommandBuffer c = commands();
    const VkClearColorValue white{{1, 1, 1, 1}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier(c, none, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdClearColorImage(c, none.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &all);
    barrier(c, none, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}
VkPipeline put_for(u32 samples) {
    VkPipeline &p = put_pipeline[samples];
    if (p) return p;
    PipelineWants w{full_vertex, module_of(std::string(shade_common) + (getenv("KOTOR_SHADE_SHOW") ? "#define SHOW\n" : "") + shade_put, false), look_layout, pass_of(samples)};
    w.multiply = !getenv("KOTOR_SHADE_SHOW"); w.samples = samples;
    return p = pipeline_make(w);
}

// ---- Pictures
void buffer_make(VkFramebuffer &b, VkRenderPass pass, std::initializer_list<const Image *> images) {
    if (b) later([o = b] { vkDestroyFramebuffer(gpu.device, o, nullptr); });
    std::vector<VkImageView> views;
    for (const Image *i : images) views.push_back(i->view);
    VkFramebufferCreateInfo c{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, pass, u32(views.size()), views.data(), (*images.begin())->width, (*images.begin())->height, 1};
    check(vkCreateFramebuffer(gpu.device, &c, nullptr, &b), "vkCreateFramebuffer");
}
void picture_make(Image &i, u32 w, u32 h, VkFormat f, VkImageUsageFlags usage) {
    image_drop(i);
    i = image_create(w, h, 1, false, f, usage, f == DEPTH || f == MAP ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT);
}
void pictures_make(u32 w, u32 h, u32 divide, u32 map) {
    constexpr VkImageUsageFlags colour = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const u32 lw = (w + divide - 1) / divide, lh = (h + divide - 1) / divide;
    const bool other = normals.width != w || normals.height != h || !normals.image;
    if (other) {
        picture_make(normals, w, h, NORMAL, colour); picture_make(fars, w, h, FAR, colour); picture_make(depth, w, h, DEPTH, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        buffer_make(scene_buffer, scene_pass, {&normals, &fars, &depth});
    }
    if (!found.image || found.width != lw || found.height != lh) {
        picture_make(found, lw, lh, FOUND, colour); picture_make(smoothed, lw, lh, FOUND, colour);
        buffer_make(found_buffer, look_pass, {&found}); buffer_make(smoothed_buffer, look_pass, {&smoothed});
        note("shadows and corners at %ux%u, for %ux%u", lw, lh, w, h);
    }
    if (map && things.width != map) {
        constexpr VkImageUsageFlags deep = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        picture_make(things, map, map, MAP, deep); picture_make(walls, map, map, MAP, deep);
        buffer_make(things_buffer, map_pass, {&things}); buffer_make(walls_buffer, map_pass, {&walls});
    }
}

// ---- What has a shadow
struct Caster {
    float middle[3], radius, light[3], strength;        // light: the way to it
    std::vector<size_t> pieces; float far;
};
struct Remembered { float middle[3], light[3], strength; u32 seen; };
std::vector<Remembered> remembered;             // so that a shadow turns slowly when other lights take the place of the first
u32 last_time, picture_count;

float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void normalize3(float *v) { const float l = std::sqrt(std::max(dot3(v, v), 1e-12f)); for (int i = 0; i < 3; i++) v[i] /= l; }
float distance3(const float *a, const float *b) { const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; return std::sqrt(dot3(d, d)); }

struct Ball { float at[3], radius; };
void around_parts(const std::vector<size_t> &parts, const std::vector<Ball> &ball, float *middle, float &radius) {
    float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i : parts) for (int k = 0; k < 3; k++) { low[k] = std::min(low[k], ball[i].at[k] - ball[i].radius); high[k] = std::max(high[k], ball[i].at[k] + ball[i].radius); }
    for (int k = 0; k < 3; k++) middle[k] = (low[k] + high[k]) / 2;
    radius = 0;
    for (size_t i : parts) radius = std::max(radius, distance3(ball[i].at, middle) + ball[i].radius);
}
std::vector<Caster> casters_of(const Scene &s, const RayView &v) {
    // The parts of a character are drawn one after the other, from the same place
    std::vector<Caster> out;
    std::vector<Ball> ball(s.drawn.size());
    std::map<std::array<i32, 3>, std::vector<size_t>> groups;
    for (size_t i = 0; i < s.drawn.size(); i++) {
        const RayPiece &p = s.drawn[i];
        if (kind_of(p) != KIND_LIT) continue;
        const auto shape = s.shapes->find(p.shape);
        if (shape == s.shapes->end() || !shape->second.made) continue;
        middle_of(p, shape->second, ball[i].at, ball[i].radius);
        if (ball[i].radius > LARGEST) continue;
        groups[{i32(std::lround(p.root[0] * 50)), i32(std::lround(p.root[1] * 50)), i32(std::lround(p.root[2] * 50))}].push_back(i);
    }
    // A head and what is held are things of their own, on a body
    struct Group { std::vector<size_t> parts; float middle[3], radius; };
    std::vector<Group> bodies;
    for (auto &g : groups) {
        Group n{std::move(g.second), {}, 0};
        around_parts(n.parts, ball, n.middle, n.radius);
        bodies.push_back(std::move(n));
    }
    std::sort(bodies.begin(), bodies.end(), [](const Group &a, const Group &b) { return a.radius > b.radius; });
    auto skin = [&](size_t i) { return s.drawn[i].bones; };
    for (size_t i = 0; i < bodies.size(); i++) for (size_t j = i + 1; j < bodies.size();) {
        Group &a = bodies[i], &b = bodies[j];
        const bool alive = std::any_of(a.parts.begin(), a.parts.end(), skin);
        if (!alive || a.radius > LARGEST || b.radius > std::min(a.radius, 1.0f) * 0.7f || distance3(a.middle, b.middle) > a.radius + b.radius * 0.5f) { j++; continue; }
        a.parts.insert(a.parts.end(), b.parts.begin(), b.parts.end());
        bodies.erase(bodies.begin() + std::ptrdiff_t(j));
    }
    const float eye[3] = {v.place[3], v.place[7], v.place[11]};
    for (Group &g : bodies) {
        std::vector<size_t> &parts = g.parts;
        Caster c{};
        around_parts(parts, ball, c.middle, c.radius);
        c.far = distance3(c.middle, eye);
        if (c.radius > LARGEST || c.radius < 0.05f || c.far > FARTHEST) continue;
        // Doors fill a hole of the wall: their shadow would only be a dark slab on the floor. Large beasts have limbs
        if (c.radius > 1.5f && parts.size() < 5 && std::none_of(parts.begin(), parts.end(), skin)) continue;
        // One light, in the middle of all: the strong ones count more
        float all = 0, way[3] = {};
        for (const RayLight &l : s.lights) {
            float d[3] = {l.at[0] - c.middle[0], l.at[1] - c.middle[1], l.at[2] - c.middle[2]};
            const float far = std::sqrt(dot3(d, d));
            normalize3(d);
            const float w = (l.colour[0] * 0.3f + l.colour[1] * 0.59f + l.colour[2] * 0.11f) / std::max(l.attenuation[0] + l.attenuation[1] * far + l.attenuation[2] * far * far, 0.1f);
            if (d[2] < -0.1f || w < 0.004f) continue;       // from under the floor
            all += w;
            for (int k = 0; k < 3; k++) way[k] += d[k] * w * w;
        }
        if (all <= 0) continue;
        normalize3(way);
        const float flat = std::sqrt(way[0] * way[0] + way[1] * way[1]);
        // Never longer than about twice the height; and never only under the feet, as below a lamp of the ceiling, where it would not be seen
        way[2] = std::clamp(way[2], flat * 0.55f, std::max(flat, 0.05f) * 1.3f);
        normalize3(way);
        std::copy(way, way + 3, c.light);
        const float around = s.ambient[0] * 0.3f + s.ambient[1] * 0.59f + s.ambient[2] * 0.11f;
        c.strength = std::clamp(all / (all + around * 0.7f + 0.08f), 0.0f, 1.0f) * 0.8f;
        c.pieces = std::move(parts);
        out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](const Caster &a, const Caster &b) { return a.far - a.radius < b.far - b.radius; });

    const u32 time = SDL_GetTicks();
    const float part = 1 - std::exp(-float(std::min(time - last_time, 200u)) * 0.005f);
    last_time = time; picture_count++;
    for (Caster &c : out) {
        Remembered *r = nullptr;
        float best = 0.7f;
        for (Remembered &o : remembered) if (o.seen != picture_count) if (const float d = distance3(o.middle, c.middle); d < best) { best = d; r = &o; }
        if (!r || s.other_area) { remembered.push_back({}); r = &remembered.back(); std::copy(c.light, c.light + 3, r->light); r->strength = c.strength; }
        for (int k = 0; k < 3; k++) r->light[k] += (c.light[k] - r->light[k]) * part;
        normalize3(r->light);
        r->strength += (c.strength - r->strength) * part;
        std::copy(c.middle, c.middle + 3, r->middle); r->seen = picture_count;
        std::copy(r->light, r->light + 3, c.light); c.strength = r->strength;
    }
    remembered.erase(std::remove_if(remembered.begin(), remembered.end(), [](const Remembered &r) { return picture_count - r.seen > 30; }), remembered.end());

    // The last ones go away little by little, not all at once
    const float end = out.size() > size_t(MOST_CASTERS) ? std::min(out[MOST_CASTERS].far - out[MOST_CASTERS].radius, FARTHEST) : FARTHEST;
    if (out.size() > size_t(MOST_CASTERS)) out.resize(MOST_CASTERS);
    static const bool log = getenv("KOTOR_LOG");
    if (log && picture_count % 100 == 1) for (const Caster &c : out) note("shadow of %zu parts at %.1f %.1f %.1f, %.2f large, %.1f away, light from %.2f %.2f %.2f, %.2f strong", c.pieces.size(), c.middle[0], c.middle[1], c.middle[2], c.radius, c.far, c.light[0], c.light[1], c.light[2], c.strength);
    for (Caster &c : out) c.strength *= std::clamp((end - (c.far - c.radius)) / (end * 0.2f + 0.01f), 0.0f, 1.0f);
    return out;
}
void multiply(const float *a, const float *b, float *o) {       // both with three rows
    for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) o[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + (j == 3 ? a[i * 4 + 3] : 0);
}

// ---- Drawing
struct Drawer {
    VkCommandBuffer c; const Scene &s; std::map<const Image *, VkDescriptorSet> sets; VkDescriptorSet last = nullptr;
    VkDescriptorSet set_of(const RayPicture *p) {
        const Image *i = p && p->image && p->image->view ? p->image : nullptr;
        VkDescriptorSet &d = sets[i];
        if (d) return d;
        d = descriptor_set(picture_layout);
        const VkDescriptorImageInfo n{i ? p->sampler : plain, i ? i->view : none.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, d, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &n, nullptr, nullptr};
        vkUpdateDescriptorSets(gpu.device, 1, &w, 0, nullptr);
        return d;
    }
    void piece(const RayPiece &p, Push &push) {
        const auto i = s.shapes->find(p.shape);
        if (i == s.shapes->end() || !i->second.made) return;
        const RayShape &shape = i->second;
        push.holes = p.holes; push.kind = float(kind_of(p));
        const VkDescriptorSet d = set_of(p.holes ? &p.picture : nullptr);
        if (d != last) { vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, scene_layout, 0, 1, &d, 0, nullptr); last = d; }
        vkCmdPushConstants(c, scene_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
        vkCmdBindVertexBuffers(c, 0, 1, &shape.data.buffer, &shape.data.offset);
        vkCmdBindIndexBuffer(c, shape.data.buffer, shape.data.offset + shape.index_offset, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(c, shape.triangles * 3, 1, 0, 0, 0);
    }
};
void pass_begin(VkCommandBuffer c, VkRenderPass pass, VkFramebuffer b, u32 w, u32 h, float far, bool up = false) {
    VkClearValue clear[3] = {};
    clear[pass == scene_pass ? 2 : 0].depthStencil = {far, 0};
    if (pass == look_pass) clear[0].color = {{1, 1, 1, 1}};
    const VkRenderPassBeginInfo i{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pass, b, {{0, 0}, {w, h}}, pass == scene_pass ? 3u : 1u, clear};
    vkCmdBeginRenderPass(c, &i, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport v{0, up ? float(h) : 0, float(w), up ? -float(h) : float(h), 0, 1};
    const VkRect2D r{{0, 0}, {w, h}};
    vkCmdSetViewport(c, 0, 1, &v); vkCmdSetScissor(c, 0, 1, &r);
}
}

void shade_draw(Target &t, const RayView &v, const Scene &s, bool shadows, bool corners) {
    start();
    const ShadeSettings &set = shade_settings();
    const u32 w = u32(v.width), h = u32(v.height), divide = std::max(shadows ? set.shadows : 0, corners ? set.corners : 0) <= 1 ? 2 : 1;
    const u32 map = !shadows ? 0 : set.shadows == 1 ? 2048 : 4096;
    if (!map && !things.image) pictures_make(w, h, divide, 64); else pictures_make(w, h, divide, map);

    Numbers n{};
    std::copy(v.lens, v.lens + 2, n.lens); n.size[0] = float(w); n.size[1] = float(h);
    std::copy(v.fog_colour, v.fog_colour + 3, n.fog_colour); n.fog_begin = v.fog[0]; n.fog_end = v.fog[1];
    n.slot = 1.0f / SIDE; n.soft = 0.07f; n.radius = 1.1f;
    n.corner[0] = v.x; n.corner[1] = v.y; n.divide = i32(divide);
    static const i32 looks[] = {0, 6, 8, 12}, taps[] = {0, 8, 12, 24}, slices[] = {0, 1, 2, 3}, steps[] = {0, 4, 5, 8};
    if (shadows) { n.looks = looks[set.shadows]; n.taps = taps[set.shadows]; }
    if (corners) { n.slices = slices[set.corners]; n.steps = steps[set.corners]; }

    float to_camera[12];
    inverse(v.place, to_camera);
    VkCommandBuffer c = commands();
    Drawer drawer{c, s, {}, nullptr};
    Push push{};
    std::copy(v.lens, v.lens + 2, push.lens);

    // From the camera
    pass_begin(c, scene_pass, scene_buffer, w, h, 0, true);
    int bound = -1;
    for (const RayPiece &p : s.drawn) {
        if (const int cull = !p.two_sided; cull != bound) { vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, scene_pipeline[cull]); bound = cull; }
        multiply(to_camera, p.place, push.rows);
        drawer.piece(p, push);
    }
    vkCmdEndRenderPass(c);

    // From the lights
    if (shadows) {
        const std::vector<Caster> casters = casters_of(s, v);
        n.casters = i32(casters.size());
        const float slot = float(map) / SIDE;
        std::vector<std::array<float, 12>> space(casters.size());       // from the world to the map, in metres
        for (size_t i = 0; i < casters.size(); i++) {
            const Caster &k = casters[i];
            CasterNumbers &o = n.caster[i];
            const float away[3] = {-k.light[0], -k.light[1], -k.light[2]};
            float side[3] = {away[1], -away[0], 0};
            if (dot3(side, side) < 1e-4f) { side[0] = 1; side[1] = 0; }
            normalize3(side);
            const float up[3] = {side[1] * away[2] - side[2] * away[1], side[2] * away[0] - side[0] * away[2], side[0] * away[1] - side[1] * away[0]};
            const float *const axes[3] = {side, up, away};
            for (int r = 0; r < 3; r++) { std::copy(axes[r], axes[r] + 3, &space[i][size_t(r) * 4]); space[i][size_t(r) * 4 + 3] = -dot3(axes[r], k.middle); }
            multiply(space[i].data(), v.place, o.rows);
            for (int r = 0; r < 3; r++) o.light[r] = to_camera[r * 4] * k.light[0] + to_camera[r * 4 + 1] * k.light[1] + to_camera[r * 4 + 2] * k.light[2];
            o.radius = k.radius * 1.05f + 0.15f;            // with room for the soft edge
            o.strength = k.strength; o.reach = k.radius * 2 + 4;
            o.corner[0] = float(i % SIDE) / SIDE; o.corner[1] = float(i / SIDE) / SIDE;
        }
        std::vector<bool> moves(s.drawn.size());        // what has a shadow is not a wall for another
        for (const Caster &k : casters) for (size_t j : k.pieces) moves[j] = true;
        for (const bool wall : {false, true}) {
            pass_begin(c, map_pass, wall ? walls_buffer : things_buffer, map, map, 1);
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, map_pipeline);
            for (size_t i = 0; i < casters.size(); i++) {
                const CasterNumbers &o = n.caster[i];
                const VkViewport view{o.corner[0] * float(map), o.corner[1] * float(map), slot, slot, 0, 1};
                const VkRect2D part{{i32(view.x), i32(view.y)}, {u32(slot), u32(slot)}};
                vkCmdSetViewport(c, 0, 1, &view); vkCmdSetScissor(c, 0, 1, &part);
                // Things from in front of them to behind them; walls from their middle on
                std::array<float, 12> to = space[i];
                for (size_t k = 0; k < 8; k++) to[k] /= o.radius;
                for (size_t k = 8; k < 12; k++) to[k] /= wall ? o.reach : 2 * o.radius;
                if (!wall) to[11] += 0.5f;
                auto put = [&](const RayPiece &p) { multiply(to.data(), p.place, push.rows); drawer.piece(p, push); };
                if (!wall) { for (size_t k : casters[i].pieces) put(s.drawn[k]); continue; }
                for (size_t j = 0; j < s.all.size(); j++) {         // the first of them are those drawn now
                    const RayPiece &p = s.all[j];
                    if (kind_of(p) == KIND_LIT && (j >= s.drawn.size() || moves[j])) continue;
                    const auto shape = s.shapes->find(p.shape);
                    if (shape == s.shapes->end()) continue;
                    float at[3], radius, m[3];
                    middle_of(p, shape->second, at, radius);
                    for (size_t r = 0; r < 3; r++) m[r] = dot3(&space[i][r * 4], at) + space[i][r * 4 + 3];
                    if (std::abs(m[0]) < o.radius + radius && std::abs(m[1]) < o.radius + radius && m[2] > -radius && m[2] < o.reach + radius) put(p);
                }
            }
            vkCmdEndRenderPass(c);
        }
    } else if (things.image) for (VkFramebuffer b : {things_buffer, walls_buffer}) { pass_begin(c, map_pass, b, things.width, things.width, 1); vkCmdEndRenderPass(c); }     // only to have something there

    // The picture as it is now
    blend_samples(t);
    c = commands();
    const Image *picture = &t.color;
    if (t.samples == 1) {           // it cannot be read and written at the same time
        if (!copied.image || copied.width != t.width || copied.height != t.height) picture_make(copied, t.width, t.height, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        barrier(c, t.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        barrier(c, copied, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy r{};
        r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.extent = {t.width, t.height, 1};
        vkCmdCopyImage(c, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copied.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        barrier(c, copied, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        barrier(c, t.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        picture = &copied;
    } else barrier(c, t.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    const Slice numbers = stream(sizeof n, u32(std::max<VkDeviceSize>(gpu.properties.limits.minUniformBufferOffsetAlignment, 16)));
    std::memcpy(numbers.p, &n, sizeof n);
    auto full = [&](VkPipeline p, const Image &light) {
        const VkDescriptorSet d = descriptor_set(full_layout);
        const VkDescriptorBufferInfo b{numbers.buffer, 0, sizeof n};
        const Image *const read[6] = {&normals, &fars, &things, &walls, &light, picture};
        VkDescriptorImageInfo images[6]; VkWriteDescriptorSet writes[7];
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, d, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &b, nullptr};
        for (u32 i = 0; i < 6; i++) {
            images[i] = {plain, read[i]->view, i == 2 || i == 3 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            writes[i + 1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, d, i + 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &images[i], nullptr, nullptr};
        }
        vkUpdateDescriptorSets(gpu.device, 7, writes, 0, nullptr);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, look_layout, 0, 1, &d, 1, &numbers.offset);
        vkCmdDraw(c, 3, 1, 0, 0);
    };
    pass_begin(c, look_pass, found_buffer, found.width, found.height, 0);
    full(look_pipeline, none);
    vkCmdEndRenderPass(c);
    pass_begin(c, look_pass, smoothed_buffer, found.width, found.height, 0);
    full(smooth_pipeline, found);
    vkCmdEndRenderPass(c);

    c = drawing(t);             // with more samples it draws on many, and color can be read meanwhile
    const VkViewport all{0, 0, float(t.width), float(t.height), 0, 1};
    const VkRect2D part{{v.x, v.y}, {w, h}};
    vkCmdSetViewport(c, 0, 1, &all); vkCmdSetScissor(c, 0, 1, &part);
    full(put_for(t.samples), smoothed);
    if (t.samples > 1) { c = commands(); barrier(c, t.color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); }
}
#endif
