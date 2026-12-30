// OpenGL of the system, to compare with the renderer of this project (gl_vulkan.cpp): KOTOR_OPENGL=1.
// KOTOR_OPENGL=zink asks Mesa for its OpenGL on top of Vulkan.
#include "window.hpp"
#define GL_GLEXT_PROTOTYPES
#include <SDL.h>
#include <SDL_opengl.h>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <vector>

template <class F> static F find(const char *name) {
    void *p = SDL_GL_GetProcAddress(name);
    if (!p) note("OpenGL has no %s", name);
    return reinterpret_cast<F>(p);
}
#define X(name) struct fn_##name { static void run(Guest &g) { \
    static auto f = find<decltype(&::name)>(#name); \
    if (!f) stop("%s is missing from OpenGL", #name); \
    invoke(g, f); } };
#include "gl_functions.inc"
#undef X
#define REAL(name) ([] { static auto f = find<decltype(&::name)>(#name); return f; }())

// ---- Contexts. The second one of the game shares its textures with the first, as SDL does on creation.
static std::vector<SDL_GLContext> contexts{nullptr};
static thread_local u32 current, current_dc;
static SDL_Window *window_of_dc(u32 dc) { SDL_Window *w = dc ? sdl_window_of(dc - 1) : nullptr; return w ? w : sdl_window(); }
static u32 win_wglCreateContext(u32 dc) {
    VideoTurn turn;
    SDL_Window *w = window_of_dc(dc);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, contexts.size() > 1);
    if (contexts.size() > 1 && !current) SDL_GL_MakeCurrent(w, contexts[1]);
    SDL_GLContext c = SDL_GL_CreateContext(w);
    if (!c) stop("cannot start OpenGL: %s", SDL_GetError());
    if (contexts.size() == 1) note("graphics: %s, %s", REAL(glGetString)(GL_RENDERER), REAL(glGetString)(GL_VERSION));
    SDL_GL_MakeCurrent(w, current ? contexts[current] : nullptr);
    contexts.push_back(c);
    return u32(contexts.size() - 1);
}
static u32 win_wglDeleteContext(u32 c) {
    if (c >= contexts.size() || !contexts[c]) return 0;
    VideoTurn turn;
    if (current == c) current = 0;
    SDL_GL_DeleteContext(contexts[c]); contexts[c] = nullptr;
    return 1;
}
static u32 win_wglMakeCurrent(u32 dc, u32 c) {
    VideoTurn turn;
    if (c >= contexts.size()) return 0;
    if (SDL_GL_MakeCurrent(window_of_dc(dc), contexts[c])) { note("wglMakeCurrent: %s", SDL_GetError()); return 0; }
    current = c; current_dc = c ? dc : 0;
    return 1;
}
static u32 win_wglShareLists(u32, u32) { return 1; }
static u32 win_wglGetCurrentContext() { return current; }
static u32 win_wglGetCurrentDC() { return current_dc; }
static u32 win_wglSwapIntervalEXT(i32 n) { return SDL_GL_SetSwapInterval(n) == 0; }
static u32 win_wglGetSwapIntervalEXT() { return u32(SDL_GL_GetSwapInterval()); }
static u32 text(const std::string &s) { u32 p = guest_alloc(u32(s.size() + 1)); std::memcpy(at(p), s.c_str(), s.size() + 1); return p; }
static u32 win_wglGetExtensionsStringARB(u32) { static u32 p = text("WGL_ARB_extensions_string WGL_EXT_swap_control"); return p; }

// The program copies these strings to buffers sized for the cards of 2003, so it gets only the extensions it knows.
static u32 win_glGetString(u32 what) {
    static std::map<u32, u32> made;
    if (made.count(what)) return made[what];
    const char *s = reinterpret_cast<const char *>(REAL(glGetString)(what));
    if (!s) return 0;
    std::string out = s;
    if (what == GL_EXTENSIONS) {
        static const char *known[] = {"GL_ARB_depth_texture", "GL_ARB_multitexture", "GL_ARB_texture_compression", "GL_ARB_vertex_buffer_object", "GL_ARB_vertex_program",
            "GL_ATI_fragment_shader", "GL_EXT_bgra", "GL_EXT_compiled_vertex_array", "GL_EXT_fog_coord", "GL_EXT_secondary_color", "GL_EXT_stencil_two_side",
            "GL_EXT_texture_compression_s3tc", "GL_EXT_texture_cube_map", "GL_EXT_texture_env_combine", "GL_EXT_texture_filter_anisotropic", "GL_SGIS_generate_mipmap",
            "GL_NV_register_combiners", "GL_NV_register_combiners2", "GL_NV_vertex_program", "GL_NV_texture_shader"};
        std::string all = " " + out + " ", missing;
        out.clear();
        for (const char *k : known) {
            bool there = all.find(std::string(" ") + k + " ") != std::string::npos || (!std::strcmp(k, "GL_EXT_texture_cube_map") && all.find(" GL_ARB_texture_cube_map ") != std::string::npos);
            (there ? out : missing) += std::string(k) + " ";
        }
        note("extensions: %s\nmissing: %s", out.c_str(), missing.c_str());
    }
    return made[what] = text(out);
}

// ---- Buffers. The driver maps them where the program cannot reach, so it gets a copy.
struct Mapped { u32 copy; i32 size; bool write; };
static std::map<u32, Mapped> mapped;
static std::mutex map_lock;
static u32 bound(u32 target) { GLint v = 0; REAL(glGetIntegerv)(target == GL_ARRAY_BUFFER ? GL_ARRAY_BUFFER_BINDING : GL_ELEMENT_ARRAY_BUFFER_BINDING, &v); return u32(v); }
static void win_glBufferDataARB(u32 t, u32 size, const void *p, u32 usage) { REAL(glBufferDataARB)(t, size, p, usage); }
static void win_glBufferSubDataARB(u32 t, u32 offset, u32 size, const void *p) { REAL(glBufferSubDataARB)(t, offset, size, p); }
static void win_glGetBufferSubDataARB(u32 t, u32 offset, u32 size, void *p) { REAL(glGetBufferSubDataARB)(t, offset, size, p); }
static u32 win_glMapBufferARB(u32 t, u32 access) {
    GLint size = 0; REAL(glGetBufferParameterivARB)(t, GL_BUFFER_SIZE, &size);
    if (size <= 0) return 0;
    u32 p = guest_alloc(u32(size)), b = bound(t);
    if (!p) return 0;
    REAL(glGetBufferSubDataARB)(t, 0, size, at(p));
    std::lock_guard<std::mutex> l(map_lock);
    mapped[b] = {p, size, access != GL_READ_ONLY};
    return p;
}
static u32 win_glUnmapBufferARB(u32 t) {
    std::lock_guard<std::mutex> l(map_lock);
    auto i = mapped.find(bound(t));
    if (i == mapped.end()) return 0;
    if (i->second.write) REAL(glBufferSubDataARB)(t, 0, i->second.size, at(i->second.copy));
    guest_free(i->second.copy); mapped.erase(i);
    return 1;
}
static void win_glGetBufferPointervARB(u32 t, u32, u32 *out) { std::lock_guard<std::mutex> l(map_lock); auto i = mapped.find(bound(t)); *out = i == mapped.end() ? 0 : i->second.copy; }

// ---- glu32
static u32 win_gluErrorString(u32) { static u32 p = text("OpenGL error"); return p; }
static void win_gluPerspective(double angle, double aspect, double near_, double far_) {
    double f = 1 / std::tan(angle * 3.14159265358979323846 / 360);
    GLfloat m[16] = {GLfloat(f / aspect), 0, 0, 0, 0, GLfloat(f), 0, 0, 0, 0, GLfloat((far_ + near_) / (near_ - far_)), -1, 0, 0, GLfloat(2 * far_ * near_ / (near_ - far_)), 0};
    REAL(glMultMatrixf)(m);
}
static u32 win_gluBuild2DMipmaps(u32 t, i32 inside, i32 w, i32 h, u32 format, u32 type, const void *p) {
    REAL(glTexParameteri)(t, GL_GENERATE_MIPMAP, 1);
    REAL(glTexImage2D)(t, 0, inside, w, h, 0, format, type, p);
    REAL(glTexParameteri)(t, GL_GENERATE_MIPMAP, 0);
    return 0;
}

static void do_wglGetProcAddress(Guest &g) {
    const char *name = at<char>(at<u32>(g.esp)[1]);
    u32 p = import_address(name);
    if (p && !std::strncmp(name, "gl", 2) && !SDL_GL_GetProcAddress(name)) p = 0;
    if (!p) note("wglGetProcAddress: no %s", name);
    g.eip = *at<u32>(g.esp); g.esp += 8; g.eax = p;
}

static const Import list[] = {
    {"wglGetProcAddress", do_wglGetProcAddress},
    IMPORT(wglCreateContext), IMPORT(wglDeleteContext), IMPORT(wglMakeCurrent), IMPORT(wglShareLists), IMPORT(wglGetCurrentContext), IMPORT(wglGetCurrentDC),
    IMPORT(wglSwapIntervalEXT), IMPORT(wglGetSwapIntervalEXT), IMPORT(wglGetExtensionsStringARB), IMPORT(glGetString), IMPORT(glBufferDataARB), IMPORT(glBufferSubDataARB),
    IMPORT(glGetBufferSubDataARB), IMPORT(glMapBufferARB), IMPORT(glUnmapBufferARB), IMPORT(glGetBufferPointervARB),
    IMPORT(gluErrorString), IMPORT(gluPerspective), IMPORT(gluBuild2DMipmaps),
#define X(name) {#name, fn_##name::run},
#include "gl_functions.inc"
#undef X
};
#ifdef KOTOR_NO_VULKAN
static Table table(list, std::size(list));
#else
static Table table(list, getenv("KOTOR_OPENGL") ? std::size(list) : 0);
#endif
