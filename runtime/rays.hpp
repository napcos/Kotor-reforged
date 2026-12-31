// Ray tracing, on graphics cards that have it. The scene is drawn as always; each piece of it is also kept here, with its
// place in the world. When the solid part of the scene is complete, rays go from every pixel through all that is there and
// make the picture better: shadows, light that comes back from walls and things, reflections.
#pragma once
#include "vulkan.hpp"
#include <memory>

struct RaySettings {
    int quality = 0;            // 0 off, 1 low, 2 medium, 3 high
    int shadows = 1, mirrors = 1, around = 1;       // around: the light from walls and things nearby, and its absence in corners
};
const RaySettings &ray_settings();
void ray_settings_change(const RaySettings &s);     // and writes them
bool rays_possible();                               // on this card. Only after gpu_start

// Without rays, on every card (shade.cpp). Where the same part of ray tracing is on, that one is used
constexpr int SHADE_FIRST = 2;                      // before anything is chosen
struct ShadeSettings { int shadows = SHADE_FIRST, corners = SHADE_FIRST; };     // 0 off, 1 low, 2 medium, 3 high. Corners: ambient occlusion
const ShadeSettings &shade_settings();
void shade_settings_change(const ShadeSettings &s);

// What gpu_start needs
struct RayFeatures {
    VkPhysicalDeviceBufferDeviceAddressFeaturesKHR address{}; VkPhysicalDeviceDescriptorIndexingFeaturesEXT indexing{};
    VkPhysicalDeviceScalarBlockLayoutFeaturesEXT scalar{}; VkPhysicalDeviceAccelerationStructureFeaturesKHR shapes{}; VkPhysicalDeviceRayQueryFeaturesKHR queries{};
};
bool rays_prepare(PFN_vkGetInstanceProcAddr get, VkInstance instance, std::vector<const char *> &extensions, RayFeatures &wanted);     // false: this card has none
void rays_start(PFN_vkGetInstanceProcAddr get, VkInstance instance);        // after the device was made

struct RayVertex { float at[3]; i8 normal[4]; float uv[2], light_uv[2]; u32 colour; };
struct RayPicture { std::shared_ptr<void> keeps; const Image *image = nullptr; VkSampler sampler = nullptr; };    // of a texture
struct RayPiece {               // something that the game draws
    u64 shape = 0, thing = 0;   // the same number: the same vertices; the same thing, though it may have moved its limbs
    float place[12];            // rows: from its own space to the world
    float root[3];              // where the whole thing is that it is a part of
    bool holes = false;         // where its texture has no alpha it is not there
    bool lit = false;           // by the lights: it can move. If not, its light is in a texture, or it shines
    bool two_sided = false, bones = false;     // bones: the skin of something alive
    float ambient[3], emission[3];
    RayPicture picture, light, mirror;
    u32 from = 0;               // where its vertices are in the program
};
struct RayLight { float at[3], size, colour[3], unused, attenuation[3], unused_2; };
struct RayView {                // where the camera is
    float place[12];            // rows: from the camera to the world
    float lens[2];              // half of what it shows across and down, one metre away
    int x, y, width, height;    // on the target, in pixels
    float fog[2], fog_colour[3];        // begin, end; end 0: none
};
bool rays_know(u64 shape);      // whether its vertices are not needed again
void rays_shape(u64 shape, std::vector<RayVertex> vertices, std::vector<u32> indices, bool holes, bool lasting);
void rays_add(RayPiece piece);
void rays_mirror(u32 from, RayPicture around);     // the last piece with these vertices mirrors this
void rays_light(const RayLight &l, const float ambient[3]);
bool rays_waiting();            // there are pieces and they have not been used
void scene_draw(Target &t, const RayView &v);      // the rays, and what is done without them
bool scene_wanted();            // whether anything needs the pieces
bool scene_shadows();           // whether there are shadows that take the place of those of the game
void rays_end();                // of the picture
