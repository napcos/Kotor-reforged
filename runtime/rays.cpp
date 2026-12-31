#ifndef KOTOR_NO_VULKAN
#include "scene.hpp"
#include "rays_shaders.hpp"
#include "settings.hpp"
#include "shaders.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <unordered_map>

#define RAY_FUNCTIONS(X) \
    X(GetBufferDeviceAddressKHR) X(CreateAccelerationStructureKHR) X(DestroyAccelerationStructureKHR) X(GetAccelerationStructureBuildSizesKHR) X(CmdBuildAccelerationStructuresKHR) \
    X(GetAccelerationStructureDeviceAddressKHR) X(CreateComputePipelines) X(CmdDispatch) X(FreeDescriptorSets)
#define X(n) static PFN_vk##n vk##n;
RAY_FUNCTIONS(X)
#undef X
static bool possible;
static u32 scratch_align = 256, picture_count = 0;
constexpr u32 CUBES = 32, MOST_LIGHTS = 16;

bool rays_possible() { return possible; }

// ---- The card
static const char *const wanted_extensions[] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
    VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME, VK_EXT_SCALAR_BLOCK_LAYOUT_EXTENSION_NAME, VK_KHR_SPIRV_1_4_EXTENSION_NAME, VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME};
bool rays_prepare(PFN_vkGetInstanceProcAddr get, VkInstance instance, std::vector<const char *> &extensions, RayFeatures &f) {
    if (getenv("KOTOR_NO_RAYS")) return false;
    u32 n = 0;
    vkEnumerateDeviceExtensionProperties(gpu.physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> there(n);
    vkEnumerateDeviceExtensionProperties(gpu.physical, nullptr, &n, there.data());
    for (const char *w : wanted_extensions)
        if (std::none_of(there.begin(), there.end(), [&](const VkExtensionProperties &p) { return !std::strcmp(p.extensionName, w); })) { note("no ray tracing: the card has no %s", w); return false; }
    auto features = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(get(instance, "vkGetPhysicalDeviceFeatures2"));
    auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(get(instance, "vkGetPhysicalDeviceProperties2"));
    RayFeatures h;
    auto chain = [](RayFeatures &c) {
        c.address.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_KHR; c.address.pNext = &c.indexing;
        c.indexing.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT; c.indexing.pNext = &c.scalar;
        c.scalar.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES_EXT; c.scalar.pNext = &c.shapes;
        c.shapes.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR; c.shapes.pNext = &c.queries;
        c.queries.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    };
    chain(h);
    VkPhysicalDeviceFeatures2 all{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &h.address, {}};
    features(gpu.physical, &all);
    if (!h.address.bufferDeviceAddress || !h.indexing.shaderSampledImageArrayNonUniformIndexing || !h.indexing.descriptorBindingPartiallyBound || !h.scalar.scalarBlockLayout
        || !h.shapes.accelerationStructure || !h.queries.rayQuery || !all.features.shaderStorageImageExtendedFormats) { note("no ray tracing: the card cannot do a part of it"); return false; }
    VkPhysicalDeviceAccelerationStructurePropertiesKHR shapes{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &shapes, {}};
    properties(gpu.physical, &p);
    scratch_align = std::max(shapes.minAccelerationStructureScratchOffsetAlignment, 16u);
    const VkPhysicalDeviceLimits &l = p.properties.limits;
    const u32 room = std::min({l.maxPerStageDescriptorSamplers, l.maxPerStageDescriptorSampledImages, l.maxDescriptorSetSamplers, l.maxDescriptorSetSampledImages, l.maxPerStageResources - 32});
    if (room < 256) { note("no ray tracing: only %u pictures at a time", room); return false; }
    picture_count = std::min(room - CUBES - 2, 2048u);
    f = RayFeatures();
    chain(f);
    f.address.bufferDeviceAddress = f.indexing.shaderSampledImageArrayNonUniformIndexing = f.indexing.descriptorBindingPartiallyBound = f.scalar.scalarBlockLayout = VK_TRUE;
    f.shapes.accelerationStructure = f.queries.rayQuery = VK_TRUE;
    extensions.insert(extensions.end(), std::begin(wanted_extensions), std::end(wanted_extensions));
    return true;
}
void rays_start(PFN_vkGetInstanceProcAddr get, VkInstance instance) {
#define X(n) vk##n = reinterpret_cast<PFN_vk##n>(get(instance, "vk" #n)); if (!vk##n) { note("no ray tracing: no vk" #n); return; }
    RAY_FUNCTIONS(X)
#undef X
    possible = true;
    note("ray tracing is possible, with %u pictures", picture_count);
}

// ---- Settings, in our own file
static RaySettings settings;
static bool settings_known;
const RaySettings &ray_settings() {
    if (!settings_known) {
        settings_known = true;
        auto n = [](const char *name, int v, int most) { return std::clamp(setting(OUR_SETTINGS, "KOTOR Reforged", name, v), 0, most); };
        settings = {n("RayTracing", 0, 3), n("RayShadows", 1, 1), n("RayReflections", 1, 1), n("RayLight", 1, 1)};
    }
    return settings;
}
void ray_settings_change(const RaySettings &s) {
    settings = s; settings_known = true;
    settings_change(OUR_SETTINGS, "KOTOR Reforged", {{"RayTracing", std::to_string(s.quality)}, {"RayShadows", std::to_string(s.shadows)}, {"RayReflections", std::to_string(s.mirrors)}, {"RayLight", std::to_string(s.around)}});
    note("ray tracing %d, shadows %d, reflections %d, light %d", s.quality, s.shadows, s.mirrors, s.around);
}

static ShadeSettings shade;
static bool shade_known;
const ShadeSettings &shade_settings() {
    if (!shade_known) {
        shade_known = true;
        auto n = [](const char *name) { return std::clamp(setting(OUR_SETTINGS, "KOTOR Reforged", name, SHADE_FIRST), 0, 3); };
        shade = {n("SceneShadows"), n("AmbientOcclusion")};
    }
    return shade;
}
void shade_settings_change(const ShadeSettings &s) {
    shade = s; shade_known = true;
    settings_change(OUR_SETTINGS, "KOTOR Reforged", {{"SceneShadows", std::to_string(s.shadows)}, {"AmbientOcclusion", std::to_string(s.corners)}});
    note("shadows %d, ambient occlusion %d", s.shadows, s.corners);
}

// ---- Memory of the card: large blocks, cut in parts
struct RayBlock { VkBuffer buffer; VkDeviceMemory memory; VkDeviceAddress address; VkDeviceSize size; std::map<VkDeviceSize, VkDeviceSize> free; };
static std::vector<RayBlock> blocks;
static RayPart take(VkDeviceSize size) {
    size = (std::max<VkDeviceSize>(size, 16) + 255) & ~VkDeviceSize(255);
    for (size_t b = 0; b < blocks.size(); b++) for (auto f = blocks[b].free.begin(); f != blocks[b].free.end(); ++f) if (f->second >= size) {
        const VkDeviceSize at = f->first, more = f->second - size;
        blocks[b].free.erase(f);
        if (more) blocks[b].free[at + size] = more;
        return {int(b), blocks[b].buffer, at, size, blocks[b].address + at};
    }
    RayBlock n{};
    n.size = std::max<VkDeviceSize>(size, 32 << 20);
    const VkBufferUsageFlags for_rays = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
        | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    VkBufferCreateInfo c{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, n.size, (possible ? for_rays : 0) | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
    check(vkCreateBuffer(gpu.device, &c, nullptr, &n.buffer), "vkCreateBuffer for the scene");
    VkMemoryRequirements r;
    vkGetBufferMemoryRequirements(gpu.device, n.buffer, &r);
    VkPhysicalDeviceMemoryProperties m;
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &m);
    u32 type = ~0u;
    for (u32 i = 0; i < m.memoryTypeCount && type == ~0u; i++) if (r.memoryTypeBits >> i & 1 && m.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) type = i;
    for (u32 i = 0; i < m.memoryTypeCount && type == ~0u; i++) if (r.memoryTypeBits >> i & 1) type = i;
    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
    VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, possible ? &flags : nullptr, r.size, type};
    check(vkAllocateMemory(gpu.device, &a, nullptr, &n.memory), "memory for the scene");
    check(vkBindBufferMemory(gpu.device, n.buffer, n.memory, 0), "vkBindBufferMemory");
    VkBufferDeviceAddressInfo d{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, n.buffer};
    n.address = possible ? vkGetBufferDeviceAddressKHR(gpu.device, &d) : 0;
    n.free[0] = n.size;
    blocks.push_back(n);
    return take(size);
}
static void give_back(const RayPart &p) {
    if (p.block < 0) return;
    auto &f = blocks[size_t(p.block)].free;
    VkDeviceSize offset = p.offset, size = p.size;
    auto next = f.lower_bound(offset);
    if (next != f.end() && next->first == offset + size) { size += next->second; next = f.erase(next); }
    if (next != f.begin()) { auto before = std::prev(next); if (before->first + before->second == offset) { before->second += size; return; } }
    f[offset] = size;
}
static RayPart take_once(VkDeviceSize size) { RayPart p = take(size); later([p] { give_back(p); }); return p; }      // for the frame being made
static void copy(VkCommandBuffer c, const RayPart &to, VkDeviceSize offset, const void *data, size_t size) {
    for (size_t at = 0; at < size;) {       // in parts, for the blocks of stream
        const u32 n = u32(std::min<size_t>(size - at, 8 << 20));
        Slice s = stream(n, 16);
        std::memcpy(s.p, static_cast<const u8 *>(data) + at, n);
        VkBufferCopy r{s.offset, to.offset + offset + at, n};
        vkCmdCopyBuffer(c, s.buffer, to.buffer, 1, &r);
        at += n;
    }
}
static void wait(VkCommandBuffer c, VkPipelineStageFlags from = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VkPipelineStageFlags to = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vkCmdPipelineBarrier(c, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
}

// ---- Shapes: vertices, and with ray tracing what the card makes of them to find them with a ray
static std::unordered_map<u64, RayShape> shapes;
static u32 picture_number = 1;          // of the scenes drawn with rays
static void drop(RayShape &s) {
    if (!s.made) return;
    later([data = s.data, tree = s.tree, handle = s.handle] { if (handle) vkDestroyAccelerationStructureKHR(gpu.device, handle, nullptr); give_back(data); give_back(tree); });
}
bool rays_know(u64 shape) {
    auto s = shapes.find(shape);
    if (s == shapes.end()) return false;
    s->second.used = picture_number;
    return true;
}
void rays_shape(u64 name, std::vector<RayVertex> vertices, std::vector<u32> indices, bool holes, bool lasting) {
    RayShape &s = shapes[name];
    if (s.vertex_count) return;
    s.vertex_count = u32(vertices.size()); s.triangles = u32(indices.size() / 3); s.holes = holes; s.lasting = lasting; s.used = picture_number;
    float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
    for (const RayVertex &v : vertices) for (int i = 0; i < 3; i++) { low[i] = std::min(low[i], v.at[i]); high[i] = std::max(high[i], v.at[i]); }
    float d = 0;
    for (int i = 0; i < 3; i++) { s.middle[i] = (low[i] + high[i]) / 2; d += (high[i] - low[i]) * (high[i] - low[i]) / 4; }
    s.radius = std::sqrt(d);
    s.vertices = std::move(vertices); s.indices = std::move(indices);
}
static VkAccelerationStructureGeometryKHR geometry_of(const RayShape &s) {
    VkAccelerationStructureGeometryKHR g{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR; g.flags = s.holes ? 0 : VK_GEOMETRY_OPAQUE_BIT_KHR;
    auto &t = g.geometry.triangles;
    t.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT; t.vertexData.deviceAddress = s.data.address; t.vertexStride = sizeof(RayVertex); t.maxVertex = s.vertex_count - 1;
    t.indexType = VK_INDEX_TYPE_UINT32; t.indexData.deviceAddress = s.data.address + s.index_offset;
    return g;
}
static VkAccelerationStructureKHR tree_make(RayPart &place, VkDeviceSize size, VkAccelerationStructureTypeKHR type) {
    VkAccelerationStructureCreateInfoKHR c{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR, nullptr, 0, place.buffer, place.offset, size, type, 0};
    VkAccelerationStructureKHR a;
    check(vkCreateAccelerationStructureKHR(gpu.device, &c, nullptr, &a), "vkCreateAccelerationStructureKHR");
    return a;
}
static VkDeviceAddress address_of(VkAccelerationStructureKHR a) {
    VkAccelerationStructureDeviceAddressInfoKHR i{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, nullptr, a};
    return vkGetAccelerationStructureDeviceAddressKHR(gpu.device, &i);
}
static void shapes_make(const std::vector<RayShape *> &fresh, bool trees) {
    if (fresh.empty()) return;
    std::vector<VkAccelerationStructureGeometryKHR> geometries(fresh.size());
    std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos(fresh.size());
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges(fresh.size());
    std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> range(fresh.size());
    std::vector<VkDeviceSize> scratch(fresh.size());
    VkDeviceSize work = 0;
    VkCommandBuffer c = commands();
    for (size_t i = 0; i < fresh.size(); i++) {
        RayShape &s = *fresh[i];
        s.index_offset = s.vertices.size() * sizeof(RayVertex);
        s.data = take(s.index_offset + s.indices.size() * 4);
        copy(c, s.data, 0, s.vertices.data(), s.index_offset);
        copy(c, s.data, s.index_offset, s.indices.data(), s.indices.size() * 4);
        s.vertices = {}; s.indices = {};
        s.made = true;
        if (!trees) continue;
        geometries[i] = geometry_of(s);
        VkAccelerationStructureBuildGeometryInfoKHR &b = infos[i];
        b = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        b.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR; b.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        b.flags = s.lasting ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
        b.geometryCount = 1; b.pGeometries = &geometries[i];
        VkAccelerationStructureBuildSizesInfoKHR z{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(gpu.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b, &s.triangles, &z);
        s.tree = take(z.accelerationStructureSize);
        s.handle = tree_make(s.tree, z.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);
        s.address = address_of(s.handle);
        b.dstAccelerationStructure = s.handle;
        scratch[i] = work;
        work += (z.buildScratchSize + scratch_align - 1) / scratch_align * scratch_align;
        ranges[i] = {s.triangles, 0, 0, 0}; range[i] = &ranges[i];
    }
    wait(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT);
    if (!trees) return;
    const RayPart room = take_once(work + scratch_align);
    const VkDeviceAddress base = (room.address + scratch_align - 1) / scratch_align * scratch_align;
    for (size_t i = 0; i < fresh.size(); i++) infos[i].scratchData.deviceAddress = base + scratch[i];
    wait(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
    vkCmdBuildAccelerationStructuresKHR(c, u32(fresh.size()), infos.data(), range.data());
}

// ---- The scene
static std::vector<RayPiece> pieces;            // of this picture
static std::unordered_map<u64, RayPiece> before;            // where the things that move were
struct RayKept { RayPiece piece; u32 seen; };
static std::unordered_map<u64, RayKept> kept;      // what does not move stays here when the camera turns away from it: it still makes shadows and is mirrored
static std::vector<RayLight> lights;
static float ambient[4];                        // the last one: how many
static bool used;                               // the pieces of this picture

static u64 mix(u64 h, u64 v) { h = (h ^ v) * 0x9e3779b97f4a7c15; return h ^ h >> 29; }
static u64 place_of(const RayPiece &p) { u64 h = p.shape; for (float v : p.place) h = mix(h, u64(std::lround(double(v) * 200))); return h; }
void rays_add(RayPiece p) { pieces.push_back(std::move(p)); }
void rays_mirror(u32 from, RayPicture around) { for (auto p = pieces.rbegin(); p != pieces.rend(); ++p) if (p->from == from) { p->mirror = std::move(around); return; } }
void rays_light(const RayLight &l, const float a[3]) {
    for (int i = 0; i < 3; i++) ambient[i] += a[i];
    ambient[3]++;
    for (RayLight &o : lights) {
        const float x = o.at[0] - l.at[0], y = o.at[1] - l.at[1], z = o.at[2] - l.at[2];
        if (x * x + y * y + z * z > 0.01f) continue;
        for (int i = 0; i < 3; i++) o.colour[i] = std::max(o.colour[i], l.colour[i]);
        return;
    }
    lights.push_back(l);
}
bool rays_waiting() { return !used && !pieces.empty(); }
static bool rays_on() { return possible && settings.quality; }
bool scene_wanted() { return (ray_settings().quality && possible) || shade_settings().shadows || shade_settings().corners; }
bool scene_shadows() { return (ray_settings().quality && possible && settings.shadows) || shade_settings().shadows; }
void rays_end() {
    static bool with_trees;
    if (with_trees != rays_on()) {      // the shapes on the card are not enough for the rays, or have too much
        with_trees = !with_trees;
        for (auto &s : shapes) drop(s.second);
        shapes.clear(); kept.clear(); before.clear();
    }
    pieces.clear(); lights.clear(); std::fill(ambient, ambient + 4, 0.0f); used = false;
}

struct RayThing {      // as in the shaders
    VkDeviceAddress vertices, indices; float before[12]; float ambient[3], emission[3]; i32 picture, light, mirror, kind;
};
static_assert(sizeof(RayThing) == 104);
struct RayFrame {
    float camera[12], before[12], lens[2], lens_before[2], fog_colour[3], fog_begin, fog_end, ambient[3];
    i32 size[2], light_size[2], corner[2], divide, lights, shadows, mirrors, around, rays, shadow_rays, number, fresh;
    RayLight light[MOST_LIGHTS];
};
static_assert(sizeof(RayLight) == 48);

// ---- Pictures that the shaders write
enum { SEEN, SEEN_BEFORE, COLOUR, MOVED, AROUND, AROUND_BEFORE, SHADE, SHADE_BEFORE, AROUND_A, SHADE_A, AROUND_B, SHADE_B, FINISHED, WORK };
static Image work[WORK];
static int work_width, work_height, work_divide;
static bool fresh = true;           // nothing to take from the picture before
static RayView view_before;
static u32 last_picture;

static VkDescriptorSetLayout set_layout, put_layout; static VkPipelineLayout layout, put_pipeline_layout; static VkDescriptorPool pool; static VkSampler plain_sampler;
static VkPipeline see, light_pass, smooth, finish; static std::map<u32, VkPipeline> put;
static VkShaderModule put_modules[2];

static VkShaderModule module_of(const std::string &text, u32 stage) {
    const std::vector<u32> code = compile_for(text, stage);
    if (code.empty()) stop("a shader for ray tracing could not be made");
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, code.size() * 4, code.data()};
    VkShaderModule m;
    check(vkCreateShaderModule(gpu.device, &c, nullptr, &m), "vkCreateShaderModule");
    return m;
}
static VkPipeline compute(const char *text) {
    std::string all = rays_common;
    for (auto [name, value] : {std::pair<const char *, u32>{"PICTURES", picture_count}, {"CUBES", CUBES}}) { const size_t at = all.find(std::string("[") + name + "]"); all.replace(at + 1, std::strlen(name), std::to_string(value)); }
    VkComputePipelineCreateInfo c{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    c.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module_of(all + text, VK_SHADER_STAGE_COMPUTE_BIT), "main", nullptr};
    c.layout = layout;
    VkPipeline p;
    check(vkCreateComputePipelines(gpu.device, nullptr, 1, &c, nullptr, &p), "vkCreateComputePipelines");
    return p;
}
static void start() {
    if (see) return;
    std::vector<VkDescriptorSetLayoutBinding> b;
    auto add = [&](VkDescriptorType t, u32 n = 1) { b.push_back({u32(b.size()), t, n, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}); };
    add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER); add(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR); add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    add(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, picture_count); add(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, CUBES); add(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    for (int i = 0; i < WORK; i++) add(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    std::vector<VkDescriptorBindingFlagsEXT> flags(b.size(), 0);
    flags[3] = flags[4] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT_EXT;
    VkDescriptorSetLayoutBindingFlagsCreateInfoEXT f{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO_EXT, nullptr, u32(flags.size()), flags.data()};
    VkDescriptorSetLayoutCreateInfo s{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &f, 0, u32(b.size()), b.data()};
    check(vkCreateDescriptorSetLayout(gpu.device, &s, nullptr, &set_layout), "vkCreateDescriptorSetLayout");
    const VkDescriptorSetLayoutBinding one{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    s = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &one};
    check(vkCreateDescriptorSetLayout(gpu.device, &s, nullptr, &put_layout), "vkCreateDescriptorSetLayout");
    const VkPushConstantRange step{VK_SHADER_STAGE_COMPUTE_BIT, 0, 8}, corner{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8};
    VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &set_layout, 1, &step};
    check(vkCreatePipelineLayout(gpu.device, &l, nullptr, &layout), "vkCreatePipelineLayout");
    l.pSetLayouts = &put_layout; l.pPushConstantRanges = &corner;
    check(vkCreatePipelineLayout(gpu.device, &l, nullptr, &put_pipeline_layout), "vkCreatePipelineLayout");
    const u32 sets = 4;             // two frames at a time, and one that was sent early
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, sets}, {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, sets}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * (picture_count + CUBES + 2)}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets * WORK}};
    VkDescriptorPoolCreateInfo p{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, sets * 2, 5, sizes};
    check(vkCreateDescriptorPool(gpu.device, &p, nullptr, &pool), "vkCreateDescriptorPool");
    VkSamplerCreateInfo n{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    n.addressModeU = n.addressModeV = n.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(gpu.device, &n, nullptr, &plain_sampler), "vkCreateSampler");
    see = compute(rays_see); light_pass = compute(rays_light_shader); smooth = compute(rays_smooth); finish = compute(rays_finish);
    put_modules[0] = module_of(rays_put_vertex, VK_SHADER_STAGE_VERTEX_BIT); put_modules[1] = module_of(rays_put_fragment, VK_SHADER_STAGE_FRAGMENT_BIT);
}
static VkPipeline put_pipeline(u32 samples) {
    VkPipeline &p = put[samples];
    if (p) return p;
    VkPipelineShaderStageCreateInfo stages[2] = {};
    for (int i = 0; i < 2; i++) stages[i] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT, put_modules[i], "main", nullptr};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo many{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; many.rasterizationSamples = VkSampleCountFlagBits(samples);
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState blend{}; blend.colorWriteMask = 7;
    VkPipelineColorBlendStateCreateInfo colors{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &blend, {}};
    const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamics{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dynamic};
    VkGraphicsPipelineCreateInfo c{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    c.stageCount = 2; c.pStages = stages; c.pVertexInputState = &input; c.pInputAssemblyState = &assembly; c.pViewportState = &view; c.pRasterizationState = &raster; c.pMultisampleState = &many;
    c.pDepthStencilState = &depth; c.pColorBlendState = &colors; c.pDynamicState = &dynamics; c.layout = put_pipeline_layout; c.renderPass = pass_of(samples);
    check(vkCreateGraphicsPipelines(gpu.device, nullptr, 1, &c, nullptr, &p), "vkCreateGraphicsPipelines");
    return p;
}
static void work_make(int width, int height, int divide) {
    if (width == work_width && height == work_height && divide == work_divide) return;
    for (Image &i : work) image_drop(i);
    work_width = width; work_height = height; work_divide = divide; fresh = true;
    const u32 w = u32(width), h = u32(height), lw = u32((width + divide - 1) / divide), lh = u32((height + divide - 1) / divide);
    static const VkFormat formats[WORK] = {VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM};
    VkCommandBuffer c = commands();
    for (int i = 0; i < WORK; i++) {
        const bool small = i >= AROUND && i <= SHADE_B;
        work[i] = image_create(small ? lw : w, small ? lh : h, 1, false, formats[i], VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        barrier(c, work[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        const VkClearColorValue none{};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(c, work[i].image, VK_IMAGE_LAYOUT_GENERAL, &none, 1, &all);
        barrier(c, work[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    }
    note("ray tracing at %dx%d, light at %ux%u", width, height, lw, lh);
}
void inverse(const float *a, float *o) {     // of a turn and a move
    for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) o[i * 4 + j] = a[j * 4 + i]; o[i * 4 + 3] = -(a[i] * a[3] + a[4 + i] * a[7] + a[8 + i] * a[11]); }
}
void middle_of(const RayPiece &p, const RayShape &s, float *at, float &radius) {
    for (int i = 0; i < 3; i++) at[i] = p.place[i * 4] * s.middle[0] + p.place[i * 4 + 1] * s.middle[1] + p.place[i * 4 + 2] * s.middle[2] + p.place[i * 4 + 3];
    radius = s.radius * std::sqrt(p.place[0] * p.place[0] + p.place[4] * p.place[4] + p.place[8] * p.place[8]);
}

int kind_of(const RayPiece &p) { return p.emission[0] + p.emission[1] + p.emission[2] > 1.2f && !p.light.image ? KIND_SHINING : p.lit ? KIND_LIT : p.light.image ? KIND_FIXED : KIND_SHINING; }      // lamps and screens shine by themselves

static void rays_go(Target &t, const RayView &v, const Scene &scene);
void scene_draw(Target &t, const RayView &v) {
    used = true;
    if (pieces.empty() || v.width < 16 || v.height < 16) return;
    const bool rays = rays_on();
    float to_camera[12];
    inverse(v.place, to_camera);

    // What does not move and was seen before. In another area there is nothing of it
    size_t again = 0, still = 0;
    for (const RayPiece &p : pieces) if (!p.lit) {
        still++;
        auto [k, is_new] = kept.try_emplace(place_of(p));
        again += !is_new;
        k->second.piece = p; k->second.seen = picture_number;
    }
    const bool other_area = still && !again;
    if (other_area) { for (auto k = kept.begin(); k != kept.end();) k = k->second.seen != picture_number ? kept.erase(k) : std::next(k); before.clear(); fresh = true; }
    Scene scene{pieces, pieces, {}, {}, &shapes, other_area};
    std::vector<RayPiece> &all = scene.all;
    for (auto k = kept.begin(); k != kept.end();) {
        auto s = shapes.find(k->second.piece.shape);
        if (k->second.seen == picture_number) { ++k; continue; }
        bool keep = s != shapes.end() && picture_number - k->second.seen < 20000;
        if (keep) {         // in the middle of the view, but not drawn: it is not there any more, or cannot be seen
            float at[3], radius, c[3];
            middle_of(k->second.piece, s->second, at, radius);
            for (int i = 0; i < 3; i++) c[i] = to_camera[i * 4] * at[0] + to_camera[i * 4 + 1] * at[1] + to_camera[i * 4 + 2] * at[2] + to_camera[i * 4 + 3];
            if (c[2] < -radius && std::abs(c[0]) < -c[2] * v.lens[0] * 0.9f && std::abs(c[1]) < -c[2] * v.lens[1] * 0.9f) keep = false;
        }
        if (!keep) { k = kept.erase(k); continue; }
        s->second.used = picture_number;
        all.push_back(k->second.piece);
        ++k;
    }

    // Shapes
    std::vector<RayShape *> to_make;
    for (const RayPiece &p : all) { RayShape &s = shapes[p.shape]; if (!s.made && s.vertex_count && !s.vertices.empty() && std::find(to_make.begin(), to_make.end(), &s) == to_make.end()) to_make.push_back(&s); }
    shapes_make(to_make, rays);

    // The lights nearest to the camera first
    const float eye[3] = {v.place[3], v.place[7], v.place[11]};
    auto weight = [&](const RayLight &l) { float d = 0; for (int i = 0; i < 3; i++) d += (l.at[i] - eye[i]) * (l.at[i] - eye[i]); d = std::sqrt(d); return std::max({l.colour[0], l.colour[1], l.colour[2]}) / std::max(l.attenuation[0] + l.attenuation[1] * d + l.attenuation[2] * d * d, 0.01f); };
    std::sort(lights.begin(), lights.end(), [&](const RayLight &a, const RayLight &o) { return weight(a) > weight(o); });
    scene.lights = lights;
    for (int i = 0; i < 3; i++) scene.ambient[i] = ambient[3] > 0 ? ambient[i] / ambient[3] : 0.3f;

    // What the rays do not do is done without them
    if (rays) rays_go(t, v, scene);
    const ShadeSettings &shade = shade_settings();
    const bool shadows = shade.shadows && !(rays && settings.shadows), corners = shade.corners && !(rays && settings.around);
    if (shadows || corners) shade_draw(t, v, scene, shadows, corners);

    // What was not used for some time goes away
    for (auto i = shapes.begin(); i != shapes.end();) if (picture_number - i->second.used > (i->second.lasting ? 300u : 0u)) { drop(i->second); i = shapes.erase(i); } else ++i;
    if (getenv("KOTOR_LOG") && picture_number % 200 == 1) note("the scene: %zu things, %zu drawn now, %zu shapes, %zu lights, %zu MB", all.size(), pieces.size(), shapes.size(), lights.size(), blocks.size() * 32);
    picture_number++;
}
static void rays_go(Target &t, const RayView &v, const Scene &scene) {
    const std::vector<RayPiece> &all = scene.all;
    start();
    const RaySettings &set = ray_settings();
    if (last_picture + 1 != picture_number) fresh = true;       // it was off for some time
    VkCommandBuffer c = commands();

    // Pictures and things
    std::vector<VkDescriptorImageInfo> pictures, cubes; std::unordered_map<const void *, i32> number;
    auto picture = [&](const RayPicture &p, std::vector<VkDescriptorImageInfo> &list, u32 most) {
        if (!p.image || !p.image->view) return -1;
        auto [n, is_new] = number.try_emplace(p.image, i32(list.size()));
        if (is_new) { if (list.size() >= most) { n->second = -1; return -1; } list.push_back({p.sampler, p.image->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}); }
        return n->second;
    };
    std::vector<RayThing> things; std::vector<VkAccelerationStructureInstanceKHR> instances;
    std::unordered_map<u64, RayPiece> now; std::unordered_map<u64, int> times;
    for (const RayPiece &p : all) {
        const RayShape &s = shapes[p.shape];
        if (!s.handle) continue;
        RayThing n{};
        n.vertices = s.data.address; n.indices = s.data.address + s.index_offset;
        std::memcpy(n.before, p.place, sizeof n.before); std::memcpy(n.ambient, p.ambient, 12); std::memcpy(n.emission, p.emission, 12);
        n.picture = picture(p.picture, pictures, picture_count); n.light = picture(p.light, pictures, picture_count); n.mirror = picture(p.mirror, cubes, CUBES);
        n.kind = kind_of(p);
        if (p.lit) {        // where it was: things that are the same are counted in the order they are drawn
            const u64 name = mix(p.thing, u64(times[p.thing]++));
            if (auto b = before.find(name); b != before.end()) std::memcpy(n.before, b->second.place, sizeof n.before);
            RayPiece light_one; std::memcpy(light_one.place, p.place, sizeof p.place);
            now.emplace(name, light_one);
        }
        VkAccelerationStructureInstanceKHR i{};
        std::memcpy(i.transform.matrix, p.place, sizeof p.place);
        i.instanceCustomIndex = u32(things.size()) & 0xffffff; i.mask = u8(n.kind == 3 ? 4 : n.kind);
        i.flags = p.two_sided ? VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR : 0;     // the front is as in OpenGL, counted against the clock, in a world with the right hand
        i.accelerationStructureReference = s.address;
        things.push_back(n); instances.push_back(i);
    }
    before = std::move(now);
    if (things.empty()) return;
    const RayPart things_at = take_once(things.size() * sizeof(RayThing)), instances_at = take_once(instances.size() * sizeof instances[0]);
    copy(c, things_at, 0, things.data(), things.size() * sizeof(RayThing));
    copy(c, instances_at, 0, instances.data(), instances.size() * sizeof instances[0]);
    wait(c, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
    VkAccelerationStructureGeometryKHR g{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    g.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR, nullptr, VK_FALSE, {instances_at.address}};
    VkAccelerationStructureBuildGeometryInfoKHR b{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    b.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR; b.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR; b.geometryCount = 1; b.pGeometries = &g;
    const u32 count = u32(instances.size());
    VkAccelerationStructureBuildSizesInfoKHR z{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    vkGetAccelerationStructureBuildSizesKHR(gpu.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b, &count, &z);
    RayPart world_at = take_once(z.accelerationStructureSize); const RayPart scratch = take_once(z.buildScratchSize + scratch_align);
    VkAccelerationStructureKHR world = tree_make(world_at, z.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
    later([world] { vkDestroyAccelerationStructureKHR(gpu.device, world, nullptr); });
    b.dstAccelerationStructure = world; b.scratchData.deviceAddress = (scratch.address + scratch_align - 1) / scratch_align * scratch_align;
    const VkAccelerationStructureBuildRangeInfoKHR range{count, 0, 0, 0}, *ranges = &range;
    vkCmdBuildAccelerationStructuresKHR(c, 1, &b, &ranges);

    // The numbers that the shaders read
    const int divide = set.quality == 1 ? 2 : 1;
    std::swap(work[SEEN], work[SEEN_BEFORE]); std::swap(work[AROUND], work[AROUND_BEFORE]); std::swap(work[SHADE], work[SHADE_BEFORE]);
    work_make(v.width, v.height, divide);
    RayFrame f{};
    std::memcpy(f.camera, v.place, 48); std::memcpy(f.lens, v.lens, 8);
    inverse(fresh ? v.place : view_before.place, f.before); std::memcpy(f.lens_before, fresh ? v.lens : view_before.lens, 8);
    std::memcpy(f.fog_colour, v.fog_colour, 12); f.fog_begin = v.fog[0]; f.fog_end = v.fog[1];
    std::copy(scene.ambient, scene.ambient + 3, f.ambient);
    f.size[0] = v.width; f.size[1] = v.height; f.light_size[0] = i32(work[AROUND].width); f.light_size[1] = i32(work[AROUND].height); f.corner[0] = v.x; f.corner[1] = v.y; f.divide = divide;
    f.lights = i32(std::min<size_t>(lights.size(), MOST_LIGHTS));
    std::copy(lights.begin(), lights.begin() + f.lights, f.light);
    f.shadows = set.shadows; f.mirrors = set.mirrors; f.around = set.around; f.rays = set.quality == 3 ? 3 : 1; f.shadow_rays = set.quality == 3 ? 2 : 1;
    f.number = i32(picture_number); f.fresh = fresh;
    const Slice numbers = stream(sizeof f, u32(std::max<VkDeviceSize>(gpu.properties.limits.minUniformBufferOffsetAlignment, 16)));
    std::memcpy(numbers.p, &f, sizeof f);

    blend_samples(t);
    c = commands();
    barrier(c, t.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &set_layout};
    VkDescriptorSet s;
    check(vkAllocateDescriptorSets(gpu.device, &a, &s), "vkAllocateDescriptorSets for ray tracing");
    later([s] { vkFreeDescriptorSets(gpu.device, pool, 1, &s); });
    std::vector<VkWriteDescriptorSet> w;
    auto write = [&](u32 binding, VkDescriptorType type, u32 n) -> VkWriteDescriptorSet & { w.push_back({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s, binding, 0, n, type, nullptr, nullptr, nullptr}); return w.back(); };
    const VkDescriptorBufferInfo b0{numbers.buffer, numbers.offset, sizeof f}, b2{things_at.buffer, things_at.offset, things.size() * sizeof(RayThing)};
    const VkWriteDescriptorSetAccelerationStructureKHR b1{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR, nullptr, 1, &world};
    const VkDescriptorImageInfo b5{plain_sampler, t.color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo images[WORK];
    write(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1).pBufferInfo = &b0; write(1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1).pNext = &b1; write(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1).pBufferInfo = &b2;
    if (!pictures.empty()) write(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, u32(pictures.size())).pImageInfo = pictures.data();
    if (!cubes.empty()) write(4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, u32(cubes.size())).pImageInfo = cubes.data();
    write(5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1).pImageInfo = &b5;
    for (int i = 0; i < WORK; i++) { images[i] = {nullptr, work[i].view, VK_IMAGE_LAYOUT_GENERAL}; write(u32(6 + i), VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1).pImageInfo = &images[i]; }
    vkUpdateDescriptorSets(gpu.device, u32(w.size()), w.data(), 0, nullptr);

    wait(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &s, 0, nullptr);
    auto run = [&](VkPipeline p, i32 width, i32 height, i32 size = 0, i32 from = 0) {
        const i32 step[2] = {size, from};
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        vkCmdPushConstants(c, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, step);
        vkCmdDispatch(c, u32(width + 7) / 8, u32(height + 7) / 8, 1);
        wait(c);
    };
    run(see, v.width, v.height);
    if (set.shadows || set.around) {
        run(light_pass, f.light_size[0], f.light_size[1]);
        run(smooth, f.light_size[0], f.light_size[1], 1, 0); run(smooth, f.light_size[0], f.light_size[1], 2, 1); run(smooth, f.light_size[0], f.light_size[1], 4, 2);
    } else run(light_pass, f.light_size[0], f.light_size[1]), run(smooth, f.light_size[0], f.light_size[1], 1, 0);
    run(finish, v.width, v.height);
    wait(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    barrier(c, t.color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    const VkDescriptorSet one = descriptor_set(put_layout);
    const VkDescriptorImageInfo result{plain_sampler, work[FINISHED].view, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet r{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, one, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &result, nullptr, nullptr};
    vkUpdateDescriptorSets(gpu.device, 1, &r, 0, nullptr);
    c = drawing(t);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, put_pipeline(t.samples));
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, put_pipeline_layout, 0, 1, &one, 0, nullptr);
    vkCmdPushConstants(c, put_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8, f.corner);
    const VkViewport full{0, 0, float(t.width), float(t.height), 0, 1};
    const VkRect2D part{{v.x, v.y}, {u32(v.width), u32(v.height)}};
    vkCmdSetViewport(c, 0, 1, &full); vkCmdSetScissor(c, 0, 1, &part);
    vkCmdDraw(c, 3, 1, 0, 0);

    view_before = v; fresh = false; last_picture = picture_number;
}
#endif
