// The part of the renderer that talks to Vulkan: device, memory, windows, frames. No OpenGL here.
#pragma once
#define VK_NO_PROTOTYPES
#include "guest.hpp"
#include <functional>
#include <vector>
#include <vulkan/vulkan.h>
struct SDL_Window;

#define VULKAN_FUNCTIONS(X) \
    X(DestroySurfaceKHR) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceFeatures) X(GetPhysicalDeviceMemoryProperties) \
    X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceFormatProperties) X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfacePresentModesKHR) X(EnumerateDeviceExtensionProperties) X(CreateDevice) X(GetDeviceQueue) X(DeviceWaitIdle) \
    X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR) X(QueueSubmit) X(QueueWaitIdle) \
    X(CreateCommandPool) X(ResetCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(CreateFence) X(WaitForFences) X(ResetFences) X(CreateSemaphore) X(DestroySemaphore) \
    X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) \
    X(CreateImageView) X(DestroyImageView) X(AllocateMemory) X(FreeMemory) X(MapMemory) X(CreateSampler) X(CreateRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) \
    X(CreateShaderModule) X(CreateDescriptorSetLayout) X(CreatePipelineLayout) X(CreateGraphicsPipelines) X(CreatePipelineCache) X(GetPipelineCacheData) \
    X(CreateDescriptorPool) X(ResetDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
    X(CmdPipelineBarrier) X(CmdPushConstants) X(CmdCopyBuffer) X(CmdCopyImage) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) X(CmdBlitImage) X(CmdResolveImage) X(CmdClearColorImage) X(CmdClearDepthStencilImage) X(CmdClearAttachments) \
    X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdDraw) X(CmdDrawIndexed) \
    X(CmdSetViewport) X(CmdSetScissor) X(CmdSetLineWidth) X(CmdSetStencilCompareMask) X(CmdSetStencilWriteMask) X(CmdSetStencilReference)
#define X(n) extern PFN_vk##n vk##n;
VULKAN_FUNCTIONS(X)
#undef X

void check(VkResult r, const char *what);       // stops the program on an error

struct Gpu {
    VkPhysicalDevice physical; VkDevice device; VkQueue queue; u32 family;
    VkPhysicalDeviceProperties properties; VkPhysicalDeviceFeatures features;
    VkFormat depth;
};
extern Gpu gpu;
VkRenderPass pass_of(u32 samples);             // the ways of drawing: 1 sample for each pixel, or more for antialiasing
u32 samples_for(u32 wanted);                    // the nearest number that the card can do, not less; 0 when it cannot
void gpu_start(SDL_Window *any);

struct Image {
    VkImage image = nullptr; VkImageView view = nullptr;
    VkFormat format; u32 width, height, levels, layers;
    int block = -1; VkDeviceSize offset, size;
};
Image image_create(u32 w, u32 h, u32 levels, bool cube, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, bool opaque = false, u32 samples = 1);
void image_drop(Image &i);                      // when no frame uses it any more
void barrier(VkCommandBuffer c, const Image &i, VkImageLayout from, VkImageLayout to, u32 level = 0, u32 levels = ~0u);

struct Target {                                 // what the game draws on, for each window; it goes to the window at the swap. Without a window: a pbuffer
    SDL_Window *window = nullptr; VkSurfaceKHR surface = nullptr; VkSwapchainKHR chain = nullptr;
    std::vector<VkImage> images; std::vector<VkSemaphore> done;
    VkExtent2D extent; int interval = 1; bool old = true;
    u32 width = 0, height = 0;                  // real; the game counts in its own pixels, scale times larger
    float scale_x = 1, scale_y = 1; u32 game_width = 0, game_height = 0;
    float zoom = 1;                             // of what is drawn, about the middle: more than 1 in a menu (menu_zoom)
    u32 samples = 1; bool blended = true;       // blended: color has what was drawn on many
    Image color, many, depth; VkFramebuffer buffer;     // many: the picture with all the samples, when they are more than 1
};
Target *target_of(SDL_Window *w);               // made on first use, and made again when the window changes size
void target_drop(SDL_Window *w);
void target_make(Target &t, u32 width, u32 height, u32 samples);
void target_free(Target &t);                    // of its pictures
void blend_samples(Target &t);                  // before color is read

struct Slice { VkBuffer buffer; u32 offset; void *p; };
Slice stream(u32 size, u32 align);              // memory for the frame being made
VkCommandBuffer commands();                     // outside of drawing, for copies
VkCommandBuffer drawing(Target &t);             // inside, for drawing on the target
VkDescriptorSet descriptor_set(VkDescriptorSetLayout l);
void relieve();                                 // sends the frame early when it holds too much memory
void flush(bool wait);
void present(Target &t, int interval);
u32 frame_number();                             // changes when commands() starts a new command buffer
void later(std::function<void()> f);            // when the current frame has ended on the card
