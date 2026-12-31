// Shaders of the Vulkan renderer: written in GLSL from the state of the game's OpenGL, then compiled to SPIR-V.
#pragma once
#include "guest.hpp"
#include <vector>

constexpr int UNITS = 6, LIGHTS = 8, SLOTS = 16;    // a slot is a vertex attribute, numbered as in ARB_vertex_program
enum Slot { POSITION = 0, WEIGHT = 1, NORMAL = 2, COLOR = 3, SECONDARY = 4, FOG_COORD = 5, TEXCOORD = 8 };

struct Uniforms {           // the same as U in shaders.cpp; matrices are stored by row
    float modelview[16], mvp[16], normal[12], texture[UNITS][16];
    float position[LIGHTS][4], ambient[LIGHTS][4], diffuse[LIGHTS][4], specular[LIGHTS][4], attenuation[LIGHTS][4];
    float material_ambient[4], material_diffuse[4], material_specular[4], emission[4], scene[4];
    float fog_color[4], fog[4];         // density, start, end, 1 / (end - start)
    float misc[4];                      // alpha reference, shininess, point size
    float environment[UNITS][4], constant[8][4];
};

struct VertexKey {          // fixed vertex processing. Compared as bytes: no gaps
    u8 lighting, lights, color_material, normalize;
    u8 units, matrices, fog_attribute, pad;
    u8 generate[UNITS][4];  // 0 none, 1 object, 2 eye, 3 sphere, 4 normal, 5 reflection
};
struct FragmentKey {
    struct Unit { u16 target, mode, rgb, alpha, source_rgb[3], source_alpha[3], operand_rgb[3], operand_alpha[3]; u16 scale_rgb, scale_alpha; };
    Unit unit[UNITS];       // target 0 is off
    u16 alpha_test;         // 0 is off
    u16 fog;
    u32 secondary;
    u32 program;            // number of an ATI fragment shader; 0 is fixed processing
};

struct AtiStep {            // one instruction of an ATI fragment shader, or a coordinate or texture read
    enum { PASS, SAMPLE, COLOR, ALPHA } kind;
    u32 op, dst, mask, modifier;
    int count;
    struct { u32 source, component, modifier; } a[3];
};
struct AtiShader { std::vector<AtiStep> steps; bool constant_set[8] = {}; float constant[8][4] = {}; };

struct ProgramText { std::string glsl; u32 attributes = 0; std::string error; };
ProgramText vertex_program(const std::string &arb);            // from an ARB vertex program
ProgramText vertex_fixed(const VertexKey &key);
std::string fragment_text(const FragmentKey &key, const AtiShader *ati);
std::vector<u32> compile(const std::string &glsl, bool vertex);
std::vector<u32> compile_for(const std::string &glsl, u32 stage);    // stage: a VkShaderStageFlagBits, compute too
