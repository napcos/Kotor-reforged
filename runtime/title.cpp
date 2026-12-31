// The main menu. Its picture is a scene of the game, drawn live: the original loads one model with a figure in a fog.
// We load the bridge of the Leviathan and Malak in its place, from the files of the game, at the window that Taris is seen from.
#include "title.hpp"
#include "display.hpp"
#include "menus.hpp"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <strings.h>

namespace {
constexpr u32 ANIMATIONS = 0xb0, MAKE_MODEL = 0x449cc0, FIND_MODEL = 0x464110, ADD_MODEL = 0x4175c0, LETTERS = 0x5e5670;
enum { SCENE_LIGHT = 0x08, SCENE_ROOM = 0x70, MODEL_MOVE = 0x18, MODEL_TIME = 0x14, MODEL_PLACE = 0x5c, MODEL_TURN = 0x60, CAMERA_PLACE = 0x18, CAMERA_TURN = 0x1c, CAMERA_WIDE = 0x44 };    // in their tables
u32 bits(float f) { u32 u; std::memcpy(&u, &f, 4); return u; }
template <class... A> u64 ask(u32 object, u32 what, const A &...a) { return call_method(at<u32>(*at<u32>(object))[what / 4], object, u32(a)...); }
struct Room {                   // memory that the program can read, for one call
    u32 p;
    explicit Room(u32 size) : p(guest_alloc(size)) {}
    explicit Room(const char *s) : p(guest_alloc(u32(std::strlen(s)) + 1)) { std::strcpy(at<char>(p), s); }
    Room(std::initializer_list<float> v) : p(guest_alloc(u32(v.size()) * 4)) { std::copy(v.begin(), v.end(), at<float>(p)); }
    ~Room() { guest_free(p); }
    Room(const Room &) = delete;
    operator u32() const { return p; }
};

// Places are counted from where Malak stands in the scene of the game with this bridge
constexpr float MALAK[3] = {34.2f, 1.95f, 0}, FACING = -12;
struct { u32 camera = 0, started = 0, model = 0; } title;

bool there(const char *model) { return u32(call(guest_function(FIND_MODEL), Room(model).p)) != 0; }
void turn_about_z(float degrees, float &w, float &z) { w = std::cos(degrees * 0.00872665f); z = std::sin(degrees * 0.00872665f); }

// The scene with Malak, for this 3D picture. False when the game does not have its parts: then the original is loaded
bool make_scene(u32 picture) {
    static const struct { const char *name; float x, y; } rooms[] = {{"m40ad_25a", 300, 50}, {"m40ad_08d", 244, 44.99f}, {"stuntroom40d", 280, 50}};
    for (const auto &r : rooms) if (!there(r.name)) return false;
    const Room malak("n_darthmalak"), none(""), still("pause2"), out(16u);
    const u32 scene = *at<u32>(picture + 0x14), camera = *at<u32>(picture + 0x18), model = scene && camera ? u32(call(guest_function(MAKE_MODEL), malak.p, none.p, 0u, 0u)) : 0;
    if (!model) return false;
    for (const auto &r : rooms) ask(scene, SCENE_ROOM, Room(r.name).p, Room({r.x - 261.353f, r.y - 55.997f, -9.1f}).p, Room({1, 0, 0, 0}).p);
    ask(scene, SCENE_LIGHT, Room({0.30f, 0.33f, 0.40f}).p);
    call_method(guest_function(ADD_MODEL), picture, model, u32(-1), 1u);
    float w, z;
    turn_about_z(FACING + 90, w, z);
    ask(model, MODEL_PLACE, out, bits(MALAK[0]), bits(MALAK[1]), bits(MALAK[2])); ask(model, MODEL_TURN, out, bits(w), 0u, 0u, bits(z));
    ask(model, MODEL_MOVE, still, bits(1), 0u, 0u); ask(model, MODEL_TIME, bits(1));
    // The lights of the menu where a character is made: without them Malak is black against the window
    if (const u32 lamps = there("char3d_light") ? u32(call(guest_function(MAKE_MODEL), Room("char3d_light").p, none.p, 0u, 0u)) : 0) {
        call_method(guest_function(ADD_MODEL), picture, lamps, u32(-1), 1u);
        turn_about_z(FACING + 195, w, z);
        ask(lamps, MODEL_PLACE, out, bits(MALAK[0]), bits(MALAK[1]), bits(MALAK[2])); ask(lamps, MODEL_TURN, out, bits(w), 0u, 0u, bits(z));
    }
    title.camera = camera; title.model = model; title.started = SDL_GetTicks();
    return true;
}
// A new model with this name in a 3D picture of the menus. What it returns, the main menu fixes its camera to
void add_model(Guest &g) {
    const u32 picture = g.ecx, back = *at<u32>(g.esp), string = at<u32>(g.esp)[1], index = at<u32>(g.esp)[2];
    const u32 name = u32(call_method(guest_function(LETTERS), string));
    u32 model = 0;
    title.camera = 0;
    if (!menus_on() || strcasecmp(at<char>(name), "mainmenu") || !make_scene(picture)) {
        model = u32(call(guest_function(MAKE_MODEL), name, Room("").p, 0u, 0u));
        if (!u32(call_method(guest_function(ADD_MODEL), picture, model, index, 1u))) model = 0;
    }
    g.eax = model; g.eip = back; g.esp += 12;
}
const Replacement list[] = { {0x417620, "add_model", add_model} };
Replacements replacements(list, std::size(list));
}

void title_frame() {
    if (!title.camera) return;
    const float t = float(SDL_GetTicks() - title.started) / 1000;
    const float sway = std::sin(t * 0.13f), rise = std::sin(t * 0.09f + 1);
    // In this animation he crosses his arms, looks to his right and his left, and lets them down. Go back and forth in its
    // middle, mostly at the moment when he looks at the player
    if (i32(*at<u32>(title.model + ANIMATIONS + 4)) > 0) {
        float *a = at<float>(at<u32>(*at<u32>(title.model + ANIMATIONS))[0]);
        const float s = std::sin(t * 0.3f);
        a[3] = a[4] = 3.05f + (s > 0 ? 1.6f : 1.0f) * s * s * s * s * s + 0.05f * std::sin(t * 1.3f);         // the seconds it is at, and goes to
    }
    // On a narrow screen the box of the menu takes more of the picture: look further to the right
    const Display &d = display();
    const float narrow = std::clamp((1.78f - float(d.width) / float(d.height)) / 0.44f, 0.f, 1.f);
    const float yaw = 192 - 5 * narrow + 0.9f * sway, pitch = 3 + 0.4f * rise;       // 0: towards the door, along -x
    float w, z, c, s;
    turn_about_z(yaw + 90, w, z);                   // the camera looks along its -z, with y up: about x first
    turn_about_z(pitch + 90, c, s);
    const Room out(16u);
    ask(title.camera, CAMERA_PLACE, out, bits(31.4f), bits(2 + 0.22f * sway), bits(1.55f + 0.05f * rise));
    ask(title.camera, CAMERA_TURN, out, bits(w * c), bits(w * s), bits(z * s), bits(z * c));
    ask(title.camera, CAMERA_WIDE, bits(52 + 5 * narrow));
}
