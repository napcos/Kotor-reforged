#ifndef KOTOR_NO_VULKAN
#include "vulkan.hpp"
#include "display.hpp"
#include "rays.hpp"
#include "window.hpp"
#include <SDL.h>
#include <SDL_vulkan.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#undef near
#undef far
static bool surface2, shared_screen;        // VK_KHR_get_surface_capabilities2, VK_EXT_full_screen_exclusive
#endif

#define X(n) PFN_vk##n vk##n;
VULKAN_FUNCTIONS(X)
#undef X
Gpu gpu;
static VkInstance instance;
static VkPhysicalDeviceMemoryProperties memory;

void check(VkResult r, const char *what) { if (r < 0) stop("Vulkan: %s: error %d", what, r); }

// ---- Device
static VKAPI_ATTR VkBool32 VKAPI_CALL said(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT *d, void *) {
    static std::map<std::string, int> times;
    if (times[d->pMessageIdName ? d->pMessageIdName : ""]++ < 3) note("VALIDATION %s", d->pMessage);
    return VK_FALSE;
}
void gpu_start(SDL_Window *any) {
    if (instance) return;
    auto get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    if (!get) stop("Vulkan is missing. A graphics driver with Vulkan 1.1 is needed. %s", SDL_GetError());
    auto create = reinterpret_cast<PFN_vkCreateInstance>(get(nullptr, "vkCreateInstance"));
    unsigned count = 0;
    SDL_Vulkan_GetInstanceExtensions(any, &count, nullptr);
    std::vector<const char *> extensions(count);
    SDL_Vulkan_GetInstanceExtensions(any, &count, extensions.data());
#ifdef _WIN32
    auto list = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(get(nullptr, "vkEnumerateInstanceExtensionProperties"));
    u32 known = 0;
    list(nullptr, &known, nullptr);
    std::vector<VkExtensionProperties> all(known);
    list(nullptr, &known, all.data());
    for (const VkExtensionProperties &x : all) if (!strcmp(x.extensionName, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) { surface2 = true; extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME); }
#endif
    const bool validate = getenv("KOTOR_VALIDATE");
    const char *layer = "VK_LAYER_KHRONOS_validation";
    if (validate) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "kotor-reforged", 1, "kotor-reforged", 1, VK_API_VERSION_1_1};
    VkInstanceCreateInfo i{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app, validate, &layer, u32(extensions.size()), extensions.data()};
    check(create(&i, nullptr, &instance), "vkCreateInstance");
#define X(n) vk##n = reinterpret_cast<PFN_vk##n>(get(instance, "vk" #n));
    VULKAN_FUNCTIONS(X)
#undef X
    if (validate) {
        VkDebugUtilsMessengerCreateInfoEXT d{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        d.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        d.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT; d.pfnUserCallback = said;
        VkDebugUtilsMessengerEXT m;
        reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(get(instance, "vkCreateDebugUtilsMessengerEXT"))(instance, &d, nullptr, &m);
    }
    VkSurfaceKHR surface;
    if (!SDL_Vulkan_CreateSurface(any, instance, &surface)) stop("Vulkan: %s", SDL_GetError());

    u32 n = 0;
    vkEnumeratePhysicalDevices(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> cards(n);
    vkEnumeratePhysicalDevices(instance, &n, cards.data());
    const char *wanted = getenv("KOTOR_GPU");
    int best = -1;
    for (u32 c = 0; c < n; c++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(cards[c], &p);
        VkPhysicalDeviceFeatures f;
        vkGetPhysicalDeviceFeatures(cards[c], &f);
        u32 q = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(cards[c], &q, nullptr);
        std::vector<VkQueueFamilyProperties> queues(q);
        vkGetPhysicalDeviceQueueFamilyProperties(cards[c], &q, queues.data());
        int family = -1;
        for (u32 j = 0; j < q && family < 0; j++) {
            VkBool32 can = 0;
            vkGetPhysicalDeviceSurfaceSupportKHR(cards[c], j, surface, &can);
            if (can && queues[j].queueFlags & VK_QUEUE_GRAPHICS_BIT) family = int(j);
        }
        note("graphics card %u: %s, Vulkan %u.%u%s", c, p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), family < 0 ? ", cannot show pictures" : "");
        if (family < 0 || p.apiVersion < VK_API_VERSION_1_1 || !f.textureCompressionBC) continue;
        int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (wanted && u32(std::atoi(wanted)) == c) score = 9;
        if (score > best) { best = score; gpu.physical = cards[c]; gpu.properties = p; gpu.features = f; gpu.family = u32(family); }
    }
    vkDestroySurfaceKHR(instance, surface, nullptr);
    if (best < 0) stop("no graphics card with Vulkan 1.1 and compressed textures");
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, gpu.family, 1, &priority};
    VkPhysicalDeviceFeatures use{};
    use.textureCompressionBC = VK_TRUE;
    use.samplerAnisotropy = gpu.features.samplerAnisotropy; use.wideLines = gpu.features.wideLines;
    use.largePoints = gpu.features.largePoints; use.fillModeNonSolid = gpu.features.fillModeNonSolid;
    std::vector<const char *> with{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
#ifdef _WIN32
    u32 offered = 0;
    vkEnumerateDeviceExtensionProperties(gpu.physical, nullptr, &offered, nullptr);
    std::vector<VkExtensionProperties> names(offered);
    vkEnumerateDeviceExtensionProperties(gpu.physical, nullptr, &offered, names.data());
    for (const VkExtensionProperties &x : names) if (surface2 && !strcmp(x.extensionName, "VK_EXT_full_screen_exclusive")) { shared_screen = true; with.push_back("VK_EXT_full_screen_exclusive"); }
    note("the driver %s be told to share the screen", shared_screen ? "can" : "cannot");
#endif
    const u32 basic = u32(with.size());
    RayFeatures ray_features;
    bool rays = rays_prepare(get, instance, with, ray_features);
    use.shaderStorageImageExtendedFormats = rays;
    VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, rays ? &ray_features.address : nullptr, 0, 1, &queue, 0, nullptr, u32(with.size()), with.data(), &use};
    VkResult made = vkCreateDevice(gpu.physical, &d, nullptr, &gpu.device);
    if (made < 0 && rays) {         // then without them
        note("no ray tracing: vkCreateDevice gives %d", made);
        rays = false; use.shaderStorageImageExtendedFormats = VK_FALSE; d.pNext = nullptr; d.enabledExtensionCount = basic;
        made = vkCreateDevice(gpu.physical, &d, nullptr, &gpu.device);
    }
    check(made, "vkCreateDevice");
    if (rays) rays_start(get, instance);
    vkGetDeviceQueue(gpu.device, gpu.family, 0, &gpu.queue);
    note("graphics: Vulkan, %s", gpu.properties.deviceName);

    gpu.depth = VK_FORMAT_D32_SFLOAT_S8_UINT;
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(gpu.physical, VK_FORMAT_D24_UNORM_S8_UINT, &p);
    if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) gpu.depth = VK_FORMAT_D24_UNORM_S8_UINT;
}
u32 samples_for(u32 wanted) {
    if (!gpu.device) return wanted <= 1;
    const VkSampleCountFlags can = gpu.properties.limits.framebufferColorSampleCounts & gpu.properties.limits.framebufferDepthSampleCounts & gpu.properties.limits.framebufferStencilSampleCounts;
    for (u32 n = 1; n <= 8; n *= 2) if (n >= wanted && can & n) return n;
    return 0;
}
VkRenderPass pass_of(u32 samples) {
    static VkRenderPass made[9];
    VkRenderPass &pass = made[samples];
    if (pass) return pass;
    VkAttachmentDescription a[2] = {};
    a[0] = {0, VK_FORMAT_R8G8B8A8_UNORM, VkSampleCountFlagBits(samples), VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    a[1] = {0, gpu.depth, VkSampleCountFlagBits(samples), VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sub.colorAttachmentCount = 1; sub.pColorAttachments = &color; sub.pDepthStencilAttachment = &depth;
    const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkSubpassDependency dep{VK_SUBPASS_EXTERNAL, 0, stages, stages, writes, writes | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0};
    VkRenderPassCreateInfo r{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, 2, a, 1, &sub, 1, &dep};
    check(vkCreateRenderPass(gpu.device, &r, nullptr, &pass), "vkCreateRenderPass");
    return pass;
}

// ---- Memory. Images share blocks; each block keeps a list of its free parts.
static u32 memory_type(u32 allowed, VkMemoryPropertyFlags wanted) {
    for (u32 i = 0; i < memory.memoryTypeCount; i++) if (allowed >> i & 1 && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
    return ~0u;
}
struct Block { VkDeviceMemory memory; u32 type; VkDeviceSize size; std::map<VkDeviceSize, VkDeviceSize> free; };
static std::vector<Block> blocks;
static void place(Image &i) {
    VkMemoryRequirements r;
    vkGetImageMemoryRequirements(gpu.device, i.image, &r);
    u32 type = memory_type(r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == ~0u) type = memory_type(r.memoryTypeBits, 0);
    auto take = [&](size_t b) {
        for (auto part = blocks[b].free.begin(); part != blocks[b].free.end(); ++part) {
            VkDeviceSize from = part->first, to = from + part->second, at = (from + r.alignment - 1) / r.alignment * r.alignment;
            if (at + r.size > to) continue;
            blocks[b].free.erase(part);
            if (at > from) blocks[b].free[from] = at - from;
            if (at + r.size < to) blocks[b].free[at + r.size] = to - at - r.size;
            i.block = int(b); i.offset = at; i.size = r.size;
            check(vkBindImageMemory(gpu.device, i.image, blocks[b].memory, at), "vkBindImageMemory");
            return true;
        }
        return false;
    };
    for (size_t b = 0; b < blocks.size(); b++) if (blocks[b].type == type && blocks[b].memory && take(b)) return;
    Block n{nullptr, type, std::max<VkDeviceSize>(r.size, 64 << 20), {}};
    VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, n.size, type};
    check(vkAllocateMemory(gpu.device, &a, nullptr, &n.memory), "memory for pictures");
    n.free[0] = n.size;
    blocks.push_back(n);
    take(blocks.size() - 1);
}
static void give_back(int block, VkDeviceSize offset, VkDeviceSize size) {
    auto &f = blocks[size_t(block)].free;
    auto next = f.lower_bound(offset);
    if (next != f.end() && next->first == offset + size) { size += next->second; next = f.erase(next); }
    if (next != f.begin()) { auto before = std::prev(next); if (before->first + before->second == offset) { before->second += size; return; } }
    f[offset] = size;
}
Image image_create(u32 w, u32 h, u32 levels, bool cube, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, bool opaque, u32 samples) {
    Image i;
    i.format = format; i.width = w; i.height = h; i.levels = levels; i.layers = cube ? 6 : 1;
    VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    c.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0; c.imageType = VK_IMAGE_TYPE_2D; c.format = format; c.extent = {w, h, 1};
    c.mipLevels = levels; c.arrayLayers = i.layers; c.samples = VkSampleCountFlagBits(samples); c.usage = usage;
    check(vkCreateImage(gpu.device, &c, nullptr, &i.image), "vkCreateImage");
    place(i);
    VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = i.image; v.viewType = cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D; v.format = format; v.subresourceRange = {aspect, 0, levels, 0, i.layers};
    if (opaque) v.components.a = VK_COMPONENT_SWIZZLE_ONE;
    check(vkCreateImageView(gpu.device, &v, nullptr, &i.view), "vkCreateImageView");
    return i;
}
void image_drop(Image &i) {
    if (!i.image) return;
    Image o = i;
    later([o] { vkDestroyImageView(gpu.device, o.view, nullptr); vkDestroyImage(gpu.device, o.image, nullptr); give_back(o.block, o.offset, o.size); });
    i = Image();
}
static void barrier(VkCommandBuffer c, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to, u32 level, u32 levels) {
    const VkAccessFlags all = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, all, all, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image,
        {aspect, level, levels, 0, VK_REMAINING_ARRAY_LAYERS}};
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}
void barrier(VkCommandBuffer c, const Image &i, VkImageLayout from, VkImageLayout to, u32 level, u32 levels) {
    barrier(c, i.image, i.format == gpu.depth ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT, from, to, level, levels == ~0u ? VK_REMAINING_MIP_LEVELS : levels);
}

// ---- Frames. The program makes one while the card draws the one before.
struct Chunk { VkBuffer buffer; VkDeviceMemory memory; u8 *p; u32 size; };
struct Frame {
    VkCommandPool pool = nullptr; VkCommandBuffer c; VkFence fence; VkSemaphore ready;
    std::vector<Chunk> chunks; size_t chunk = 0; u32 used = 0; u64 total = 0;
    std::vector<VkDescriptorPool> sets; size_t set_pool = 0; u32 sets_used = 0;
    std::vector<std::function<void()>> after;
};
static Frame frames[2];
static u32 number = 0;
static bool recording, sent[2];
static Target *active;              // the target of the render pass that is open
static Frame &frame() { return frames[number & 1]; }
u32 frame_number() { return number; }

static void begin() {
    if (recording) return;
    Frame &f = frame();
    if (!f.pool) {
        VkCommandPoolCreateInfo p{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, gpu.family};
        check(vkCreateCommandPool(gpu.device, &p, nullptr, &f.pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, f.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        check(vkAllocateCommandBuffers(gpu.device, &a, &f.c), "vkAllocateCommandBuffers");
        VkFenceCreateInfo n{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, 0};
        check(vkCreateFence(gpu.device, &n, nullptr, &f.fence), "vkCreateFence");
        VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
        check(vkCreateSemaphore(gpu.device, &s, nullptr, &f.ready), "vkCreateSemaphore");
    }
    if (sent[number & 1]) {
        check(vkWaitForFences(gpu.device, 1, &f.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        vkResetFences(gpu.device, 1, &f.fence);
        sent[number & 1] = false;
        for (size_t i = 0; i < f.after.size(); i++) f.after[i]();
        f.after.clear();
    }
    vkResetCommandPool(gpu.device, f.pool, 0);
    // A scene that needed much more than a frame does, such as the loading of an area, does not keep it
    while (f.chunks.size() > 4) { Chunk &c = f.chunks.back(); vkDestroyBuffer(gpu.device, c.buffer, nullptr); vkFreeMemory(gpu.device, c.memory, nullptr); f.chunks.pop_back(); }
    f.chunk = 0; f.used = 0; f.total = 0;
    for (VkDescriptorPool p : f.sets) vkResetDescriptorPool(gpu.device, p, 0);
    f.set_pool = 0; f.sets_used = 0;
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    check(vkBeginCommandBuffer(f.c, &b), "vkBeginCommandBuffer");
    recording = true;
}
void later(std::function<void()> f) { begin(); frame().after.push_back(std::move(f)); }
Slice stream(u32 size, u32 align) {
    begin();
    Frame &f = frame();
    f.used = (f.used + align - 1) / align * align;
    f.total += size;
    while (f.chunk < f.chunks.size() && f.used + u64(size) > f.chunks[f.chunk].size) { f.chunk++; f.used = 0; }
    if (f.chunk == f.chunks.size()) {
        Chunk c;
        c.size = std::max(size, 16u << 20);
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, c.size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
            | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
        check(vkCreateBuffer(gpu.device, &b, nullptr, &c.buffer), "vkCreateBuffer");
        VkMemoryRequirements r;
        vkGetBufferMemoryRequirements(gpu.device, c.buffer, &r);
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memory_type(r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
        check(vkAllocateMemory(gpu.device, &a, nullptr, &c.memory), "memory for a frame");
        check(vkBindBufferMemory(gpu.device, c.buffer, c.memory, 0), "vkBindBufferMemory");
        check(vkMapMemory(gpu.device, c.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void **>(&c.p)), "vkMapMemory");
        f.chunks.push_back(c); f.used = 0;
    }
    Slice s{f.chunks[f.chunk].buffer, f.used, f.chunks[f.chunk].p + f.used};
    f.used += size;
    return s;
}
VkDescriptorSet descriptor_set(VkDescriptorSetLayout l) {
    begin();
    Frame &f = frame();
    const u32 each = 512;
    if (f.sets_used == each) { f.set_pool++; f.sets_used = 0; }
    if (f.set_pool == f.sets.size()) {
        VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, each * 2}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, each * 6}};
        VkDescriptorPoolCreateInfo p{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, each, 2, sizes};
        VkDescriptorPool made;
        check(vkCreateDescriptorPool(gpu.device, &p, nullptr, &made), "vkCreateDescriptorPool");
        f.sets.push_back(made);
    }
    VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, f.sets[f.set_pool], 1, &l};
    VkDescriptorSet s;
    check(vkAllocateDescriptorSets(gpu.device, &a, &s), "vkAllocateDescriptorSets");
    f.sets_used++;
    return s;
}
VkCommandBuffer commands() {
    begin();
    if (active) { vkCmdEndRenderPass(frame().c); active = nullptr; }
    return frame().c;
}
VkCommandBuffer drawing(Target &t) {
    if (recording && active == &t) return frame().c;
    VkCommandBuffer c = commands();
    VkRenderPassBeginInfo b{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pass_of(t.samples), t.buffer, {{0, 0}, {t.width, t.height}}, 0, nullptr};
    vkCmdBeginRenderPass(c, &b, VK_SUBPASS_CONTENTS_INLINE);
    active = &t;
    t.blended = t.samples == 1;
    return c;
}
static void submit(VkSemaphore wait, VkSemaphore signal) {
    VkCommandBuffer c = commands();
    check(vkEndCommandBuffer(c), "vkEndCommandBuffer");
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, wait != nullptr, &wait, &stage, 1, &c, signal != nullptr, &signal};
    check(vkQueueSubmit(gpu.queue, 1, &s, frame().fence), "vkQueueSubmit");
    sent[number & 1] = true;
    recording = false;
    number++;
}
void flush(bool wait) { if (recording) submit(nullptr, nullptr); if (wait) check(vkDeviceWaitIdle(gpu.device), "vkDeviceWaitIdle"); }
void relieve() { if (recording && frame().total > (96u << 20)) flush(false); }

// ---- Windows
static std::map<SDL_Window *, Target> targets;
static void drop_chain(Target &t) {
    if (t.chain) vkDestroySwapchainKHR(gpu.device, t.chain, nullptr);
    for (VkSemaphore s : t.done) vkDestroySemaphore(gpu.device, s, nullptr);
    t.chain = nullptr; t.done.clear(); t.images.clear();
}
void target_free(Target &t) {
    if (!t.width) return;
    if (active == &t) commands();
    VkFramebuffer b = t.buffer;
    later([b] { vkDestroyFramebuffer(gpu.device, b, nullptr); });
    image_drop(t.color); image_drop(t.many); image_drop(t.depth);
    t.width = t.height = 0;
}
void target_drop(SDL_Window *w) {
    auto i = targets.find(w);
    if (i == targets.end()) return;
    target_free(i->second);
    flush(true);
    drop_chain(i->second);
    vkDestroySurfaceKHR(instance, i->second.surface, nullptr);
    targets.erase(i);
}
void target_make(Target &t, u32 x, u32 y, u32 samples) {
    target_free(t);
    t.width = x; t.height = y; t.samples = samples; t.blended = true;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    t.color = image_create(x, y, 1, false, VK_FORMAT_R8G8B8A8_UNORM, usage, VK_IMAGE_ASPECT_COLOR_BIT);
    if (samples > 1) t.many = image_create(x, y, 1, false, VK_FORMAT_R8G8B8A8_UNORM, usage, VK_IMAGE_ASPECT_COLOR_BIT, false, samples);
    t.depth = image_create(x, y, 1, false, gpu.depth, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, false, samples);
    VkImageView views[] = {samples > 1 ? t.many.view : t.color.view, t.depth.view};
    VkFramebufferCreateInfo n{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, pass_of(samples), 2, views, x, y, 1};
    check(vkCreateFramebuffer(gpu.device, &n, nullptr, &t.buffer), "vkCreateFramebuffer");
    VkCommandBuffer c = commands();
    VkClearColorValue black = {{0, 0, 0, 0}};
    VkClearDepthStencilValue far = {1, 0};
    VkImageSubresourceRange a{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, b{VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
    for (const Image *i : {&t.color, &t.many}) if (i->image) {
        barrier(c, *i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdClearColorImage(c, i->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &a);
        barrier(c, *i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    barrier(c, t.depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdClearDepthStencilImage(c, t.depth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &b);
    barrier(c, t.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
}
void blend_samples(Target &t) {
    if (t.blended) return;
    VkCommandBuffer c = commands();
    barrier(c, t.many, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(c, t.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageResolve r{};
    r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.extent = {t.width, t.height, 1};
    vkCmdResolveImage(c, t.many.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    barrier(c, t.many, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    barrier(c, t.color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    t.blended = true;
}
Target *target_of(SDL_Window *w) {
    auto i = targets.find(w);
    if (i == targets.end()) {
        Target t;
        t.window = w;
        if (!SDL_Vulkan_CreateSurface(w, instance, &t.surface)) stop("Vulkan: %s", SDL_GetError());
        i = targets.emplace(w, t).first;
    }
    Target &t = i->second;
    int width, height;
    SDL_Vulkan_GetDrawableSize(w, &width, &height);
    const Fit f = fit(w, std::max(width, 1), std::max(height, 1));
    u32 x = u32(f.width), y = u32(f.height);
    if (display().full && f.game_width == display().game_width && f.game_height == display().game_height) {     // not the movies
        const PictureSize &s = picture_sizes()[picture_size()];
        x = std::min(u32(s.width), gpu.properties.limits.maxImageDimension2D); y = std::min(u32(s.height), gpu.properties.limits.maxImageDimension2D);
    }
    t.game_width = u32(f.game_width); t.game_height = u32(f.game_height); t.scale_x = float(x) / f.game_width; t.scale_y = float(y) / f.game_height;
    const u32 samples = std::max(samples_for(window_samples(w)), 1u);
    if (x == t.width && y == t.height && samples == t.samples) return &t;
    note("drawing at %ux%u for %dx%d, samples %u", x, y, f.game_width, f.game_height, samples);
    target_make(t, x, y, samples);
    t.old = true;
    return &t;
}
static bool make_chain(Target &t, int interval) {
    VkSurfaceCapabilitiesKHR s;
    VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu.physical, t.surface, &s);
    if (r != VK_SUCCESS) { note("the window cannot be drawn on: %d", r); return false; }
    VkExtent2D e = s.currentExtent;
    if (e.width == ~0u) e = {std::clamp(t.width, s.minImageExtent.width, s.maxImageExtent.width), std::clamp(t.height, s.minImageExtent.height, s.maxImageExtent.height)};
    if (!e.width || !e.height) return false;        // minimized
    vkDeviceWaitIdle(gpu.device);
    u32 n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical, t.surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical, t.surface, &n, formats.data());
    VkSurfaceFormatKHR format = formats[0];
    for (const VkSurfaceFormatKHR &x : formats) if ((x.format == VK_FORMAT_B8G8R8A8_UNORM || x.format == VK_FORMAT_R8G8B8A8_UNORM) && x.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { format = x; break; }
    vkGetPhysicalDeviceSurfacePresentModesKHR(gpu.physical, t.surface, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    vkGetPhysicalDeviceSurfacePresentModesKHR(gpu.physical, t.surface, &n, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!interval) for (VkPresentModeKHR w : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR}) if (std::count(modes.begin(), modes.end(), w)) mode = w;
    u32 images = std::max(s.minImageCount, 3u);
    if (s.maxImageCount) images = std::min(images, s.maxImageCount);
    VkSwapchainKHR before = t.chain;
    VkCompositeAlphaFlagBitsKHR alpha = s.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VkCompositeAlphaFlagBitsKHR(s.supportedCompositeAlpha & (~s.supportedCompositeAlpha + 1));
    VkSwapchainCreateInfoKHR c{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, nullptr, 0, t.surface, images, format.format, format.colorSpace, e, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, s.currentTransform, alpha, mode, VK_TRUE, before};
#ifdef _WIN32
    // A driver may take the whole screen for a window of that size, and then minimize it when another window comes, as around each movie
    const VkSurfaceFullScreenExclusiveInfoEXT shared{VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT, nullptr, VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT};
    if (shared_screen) c.pNext = &shared;
#endif
    VkSwapchainKHR made;
    r = vkCreateSwapchainKHR(gpu.device, &c, nullptr, &made);
    drop_chain(t);
    if (r != VK_SUCCESS) { note("vkCreateSwapchainKHR: %d", r); return false; }
    t.chain = made; t.extent = e; t.interval = interval; t.old = false;
    vkGetSwapchainImagesKHR(gpu.device, made, &n, nullptr);
    t.images.resize(n);
    vkGetSwapchainImagesKHR(gpu.device, made, &n, t.images.data());
    t.done.resize(n);
    VkSemaphoreCreateInfo one{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
    for (VkSemaphore &x : t.done) check(vkCreateSemaphore(gpu.device, &one, nullptr, &x), "vkCreateSemaphore");
    note("window of %ux%u, %u pictures, way of showing %d", e.width, e.height, n, mode);
    return true;
}
void present(Target &t, int interval) {
    begin();
    if ((t.old || t.interval != interval) && !make_chain(t, interval)) { flush(false); return; }
    u32 i = 0;
    for (int attempt = 0;; attempt++) {
        VkResult r = vkAcquireNextImageKHR(gpu.device, t.chain, UINT64_MAX, frame().ready, nullptr, &i);
        if (r == VK_SUCCESS) break;
        if (r == VK_SUBOPTIMAL_KHR) { t.old = true; break; }
        if (r != VK_ERROR_OUT_OF_DATE_KHR || attempt == 2 || !make_chain(t, interval)) { note("no picture for the window: %d", r); t.old = true; flush(false); return; }
    }
    blend_samples(t);
    VkCommandBuffer c = commands();
    barrier(c, t.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(c, t.images[i], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1);
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[1] = {i32(t.width), i32(t.height), 1}; 
    const double scale = std::min(double(t.extent.width) / t.width, double(t.extent.height) / t.height);
    const i32 w = std::clamp(i32(t.width * scale + 0.5), 1, i32(t.extent.width)), h = std::clamp(i32(t.height * scale + 0.5), 1, i32(t.extent.height));
    b.dstOffsets[0] = {(i32(t.extent.width) - w) / 2, (i32(t.extent.height) - h) / 2, 0}; b.dstOffsets[1] = {b.dstOffsets[0].x + w, b.dstOffsets[0].y + h, 1};
    const bool same = w == i32(t.width) && h == i32(t.height);
    if (w != i32(t.extent.width) || h != i32(t.extent.height)) {        // black around a picture of another shape
        VkClearColorValue black = {{0, 0, 0, 1}};
        VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(c, t.images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
        barrier(c, t.images[i], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1);
    }
    vkCmdBlitImage(c, t.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, same ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    barrier(c, t.images[i], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0, 1);
    barrier(c, t.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    submit(frame().ready, t.done[i]);
    VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &t.done[i], 1, &t.chain, &i, nullptr};
    VkResult r = vkQueuePresentKHR(gpu.queue, &p);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) t.old = true;
    else check(r, "vkQueuePresentKHR");
}
#endif
