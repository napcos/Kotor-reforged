// The solid part of the scene that is being drawn, as rays.cpp keeps it: what the rays go through, and what shade.cpp draws again
// from the camera and from the lights.
#pragma once
#include "rays.hpp"
#include <unordered_map>

struct RayPart { int block = -1; VkBuffer buffer = nullptr; VkDeviceSize offset = 0, size = 0; VkDeviceAddress address = 0; };
struct RayShape {
    std::vector<RayVertex> vertices; std::vector<u32> indices;      // until they are on the card
    bool holes = false, lasting = false, made = false;
    u32 vertex_count = 0, triangles = 0, used = 0;
    float middle[3] = {}, radius = 0;
    RayPart data, tree; VkDeviceSize index_offset = 0;
    VkAccelerationStructureKHR handle = nullptr; VkDeviceAddress address = 0;     // with ray tracing only
};
enum RayKind { KIND_NONE, KIND_FIXED, KIND_LIT, KIND_SHINING };     // as in the shaders
struct Scene {
    std::vector<RayPiece> drawn, all;           // in this picture; and with what does not move and was seen before
    std::vector<RayLight> lights;               // the strongest at the camera first
    float ambient[3];
    std::unordered_map<u64, RayShape> *shapes;
    bool other_area;
};
int kind_of(const RayPiece &p);
void inverse(const float *a, float *o);         // of a turn and a move
void middle_of(const RayPiece &p, const RayShape &s, float *at, float &radius);
void shade_draw(Target &t, const RayView &v, const Scene &s, bool shadows, bool corners);        // shade.cpp
