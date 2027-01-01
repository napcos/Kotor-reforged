// The game for PC still has the analog commands of the Xbox (move, turn the camera), but nothing gives them a value except keys.
// Here the sticks do, and buttons become the commands of the game itself, whatever keys the player chose for them.
// In menus and dialogues, buttons are arrows, Enter and Escape, and the right stick moves the pointer.
#include "guest.hpp"
#include "launcher.hpp"
#include "navigate.hpp"
#include "pad.hpp"
#include "settings.hpp"
#include "window.hpp"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <strings.h>
#include <utility>
#include <vector>

const PadAction pad_actions[] = {
    {"None", 0, "Niente", "Nothing"},
    {"Action", 239, "Azione / attacca", "Action / attack"},
    {"CancelCombat", 240, "Annulla combattimento", "Cancel combat"},
    {"ClearAction", 245, "Annulla un'azione", "Clear one action"},
    {"Pause", 224, "Pausa", "Pause"},
    {"PreviousTarget", 204, "Bersaglio precedente", "Previous target"},
    {"NextTarget", 205, "Bersaglio successivo", "Next target"},
    {"ChangeCharacter", 206, "Cambia personaggio", "Change character"},
    {"Solo", 207, "Modalità solitaria", "Solo mode"},
    {"Freelook", 208, "Guarda intorno", "Free look"},
    {"Stealth", 264, "Furtività", "Stealth"},
    {"Flourish", 242, "Mostra l'arma", "Weapon flourish"},
    {"Target1", 226, "Bersaglio: azione 1", "Target: action 1"},
    {"Target2", 228, "Bersaglio: azione 2", "Target: action 2"},
    {"Target3", 230, "Bersaglio: azione 3", "Target: action 3"},
    {"Force", 232, "Poteri amichevoli", "Friendly powers"},
    {"Medical", 234, "Oggetti medici", "Medical items"},
    {"Other", 238, "Altri oggetti", "Other items"},
    {"Mines", 236, "Mine", "Mines"},
    {"Menu", 223, "Menu di gioco", "Game menu"},
    {"Equip", 209, "Equipaggiamento", "Equipment"},
    {"Inventory", 210, "Inventario", "Inventory"},
    {"Character", 211, "Personaggio", "Character"},
    {"Skills", 212, "Capacità e talenti", "Abilities"},
    {"Messages", 213, "Messaggi", "Messages"},
    {"Quests", 214, "Missioni", "Quests"},
    {"Map", 215, "Mappa", "Map"},
    {"Options", 216, "Opzioni", "Options"},
    {"QuickSave", 218, "Salvataggio rapido", "Quick save"},
    {"QuickLoad", 263, "Caricamento rapido", "Quick load"},
};
const int pad_action_count = int(std::size(pad_actions));
const char *const pad_button_names[PAD_BUTTONS] = {"A", "B", "X", "Y", "Back", "Start", "L3", "R3", "LB", "RB", "Up", "Down", "Left", "Right", "LT", "RT"};

const char *pad_label(int b, PadLabels labels) {
    if (b >= PAD_UP && b <= PAD_RIGHT) { static const char *const ways[2][4] = {{"Up", "Down", "Left", "Right"}, {"Su", "Giù", "Sinistra", "Destra"}}; return ways[italian()][b - PAD_UP]; }
    if (labels == PAD_PLAYSTATION && b <= PAD_Y) { static const char *const shapes[2][4] = {{"Cross", "Circle", "Square", "Triangle"}, {"Croce", "Cerchio", "Quadrato", "Triangolo"}}; return shapes[italian()][b]; }
    if (labels == PAD_STEAM && (b == PAD_BACK || b == PAD_START || b == PAD_R3)) return b == PAD_BACK ? say("Indietro", "Back") : b == PAD_START ? say("Avanti", "Forward") : say("Pad destro", "Right pad");
    static const char *const names[][PAD_BUTTONS] = {
        {"A", "B", "X", "Y", "View", "Menu", "LS", "RS", "LB", "RB", "", "", "", "", "LT", "RT"},
        {"", "", "", "", "Create", "Options", "L3", "R3", "L1", "R1", "", "", "", "", "L2", "R2"},
        {"A", "B", "X", "Y", "", "", "Stick", "", "LB", "RB", "", "", "", "", "LT", "RT"},
    };
    return names[labels == PAD_AUTO ? 0 : labels - 1][b];
}

static int action_of(const char *name) {
    for (int i = 0; i < pad_action_count; i++) if (!strcasecmp(pad_actions[i].name, name)) return i;
    return -1;
}
PadSettings::PadSettings() {
    static const char *const suggested[2][PAD_BUTTONS] = {
        {"Action", "CancelCombat", "ClearAction", "Pause", "Map", "Menu", "Solo", "Freelook", "None", "ChangeCharacter", "Target1", "Target3", "Force", "Target2", "PreviousTarget", "NextTarget"},
        {"Character", "Inventory", "Flourish", "Quests", "QuickLoad", "QuickSave", "Stealth", "None", "None", "Equip", "Medical", "Mines", "Stealth", "Other", "None", "None"},
    };
    for (int s = 0; s < 2; s++) for (int b = 0; b < PAD_BUTTONS; b++) actions[s][b] = action_of(suggested[s][b]);
}
static const char *const SECTION = "Controller";
static const char *const label_names[PAD_LABELS] = {"Auto", "Xbox", "PlayStation", "Steam"};
void PadSettings::read() {
    auto number = [](const char *name, int otherwise, int low, int high) { return std::clamp(setting(OUR_SETTINGS, SECTION, name, otherwise), low, high); };
    enabled = number("Enabled", enabled, 0, 1); prompts = number("Prompts", prompts, 0, 1); invert_x = number("InvertX", invert_x, 0, 1); invert_y = number("InvertY", invert_y, 0, 1); swap_sticks = number("SwapSticks", swap_sticks, 0, 1);
    dead_zone = number("DeadZone", dead_zone, 0, 60); sensitivity = number("Sensitivity", sensitivity, 20, 200);
    const std::string l = setting(OUR_SETTINGS, SECTION, "Labels");
    for (int i = 0; i < PAD_LABELS; i++) if (!strcasecmp(l.c_str(), label_names[i])) labels = i;
    for (int s = 0; s < 2; s++) for (int b = 0; b < PAD_BUTTONS; b++) {
        const int a = action_of(setting(OUR_SETTINGS, SECTION, (std::string(s ? "LB+" : "") + pad_button_names[b]).c_str()).c_str());
        if (a >= 0) actions[s][b] = a;
    }
}
bool PadSettings::write() const {
    std::vector<std::pair<std::string, std::string>> v = {
        {"Enabled", std::to_string(enabled)}, {"Prompts", std::to_string(prompts)}, {"Labels", label_names[labels]}, {"DeadZone", std::to_string(dead_zone)}, {"Sensitivity", std::to_string(sensitivity)},
        {"InvertX", std::to_string(invert_x)}, {"InvertY", std::to_string(invert_y)}, {"SwapSticks", std::to_string(swap_sticks)} };
    for (int s = 0; s < 2; s++) for (int b = 0; b < PAD_BUTTONS; b++) if (b != PAD_LB) v.push_back({std::string(s ? "LB+" : "") + pad_button_names[b], pad_actions[actions[s][b]].name});
    return settings_change(OUR_SETTINGS, SECTION, v);
}

// ---- The controller
static SDL_GameController *open_now; static int count = -1;       // of what was connected
static void look_for_one() {
    if (open_now && !SDL_GameControllerGetAttached(open_now)) { note("controller gone"); SDL_GameControllerClose(open_now); open_now = nullptr; }
    const int now = SDL_NumJoysticks();
    if (open_now || now == count) return;           // a new one is tried once
    count = now;
    for (int i = 0; i < now && !open_now; i++) if (SDL_IsGameController(i)) open_now = SDL_GameControllerOpen(i);
    if (open_now) { note("controller: %s", pad_name().c_str()); count = -1; }
}

// To try the program without a controller: KOTOR_PAD is a file or a pipe with lines such as "A 1" or "LX -0.5"
static SDL_Joystick *pretended; static FILE *orders;
static void pretend_start() {
    const char *path = getenv("KOTOR_PAD");
    if (!path || pretended) return;
    const int i = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
    if (i < 0 || !(pretended = SDL_JoystickOpen(i)) || !(orders = fopen(path, "r"))) { note("no pretended controller: %s", SDL_GetError()); return; }
    for (int a : {SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT}) SDL_JoystickSetVirtualAxis(pretended, a, -32768);
}
static void pretend() {
    static std::string line;
    if (!orders) return;
    clearerr(orders); fseek(orders, 0, SEEK_CUR);          // else Windows does not see what was added
    for (int c; (c = fgetc(orders)) != EOF;) {
        if (c != '\n') { line += char(c); continue; }
        char name[16]; float v;
        if (sscanf(line.c_str(), "%15s %f", name, &v) == 2) {
            static const char *const axes[] = {"LX", "LY", "RX", "RY", "LT", "RT"};
            for (int a = 0; a < 6; a++) if (!strcasecmp(axes[a], name)) SDL_JoystickSetVirtualAxis(pretended, a, Sint16((a < 4 ? v : v * 2 - 1) * 32767));
            for (int b = 0; b < PAD_LT; b++) if (!strcasecmp(pad_button_names[b], name)) SDL_JoystickSetVirtualButton(pretended, b < PAD_START ? b : b + 1, v != 0);
        }
        line.clear();
    }
}

void pad_start() {
    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER)) return;
    SDL_SetHint("SDL_JOYSTICK_HIDAPI_STEAM", "1");      // the first Steam Controller also without Steam
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)) { note("no controllers: %s", SDL_GetError()); return; }
    pretend_start();
}
void pad_stop() {
    if (open_now) SDL_GameControllerClose(open_now);
    if (pretended) SDL_JoystickClose(pretended);
    if (orders) fclose(orders);
    open_now = nullptr; pretended = nullptr; orders = nullptr; count = -1;
    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER)) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}
std::string pad_name() { const char *n = open_now ? SDL_GameControllerName(open_now) : nullptr; return n ? n : open_now ? "Controller" : ""; }
PadLabels pad_type() {
    if (!open_now) return PAD_XBOX;
    switch (SDL_GameControllerGetType(open_now)) {
        case SDL_CONTROLLER_TYPE_PS3: case SDL_CONTROLLER_TYPE_PS4: case SDL_CONTROLLER_TYPE_PS5: return PAD_PLAYSTATION;
        default: break;
    }
    return SDL_GameControllerGetVendor(open_now) == 0x28de && pad_name().find("Steam") != std::string::npos ? PAD_STEAM : PAD_XBOX;
}
PadState pad_read() {
    PadState s;
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) return s;
    pretend();
    look_for_one();
    if (!open_now) return s;
    s.connected = true;
    for (int b = 0; b < PAD_LT; b++) s.button[b] = SDL_GameControllerGetButton(open_now, SDL_GameControllerButton(b < PAD_START ? b : b + 1));
    auto axis = [](SDL_GameControllerAxis a) { return std::max(SDL_GameControllerGetAxis(open_now, a) / 32767.0f, -1.0f); };
    s.button[PAD_LT] = axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 0.35f; s.button[PAD_RT] = axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 0.35f;
    s.left[0] = axis(SDL_CONTROLLER_AXIS_LEFTX); s.left[1] = axis(SDL_CONTROLLER_AXIS_LEFTY);
    s.right[0] = axis(SDL_CONTROLLER_AXIS_RIGHTX); s.right[1] = axis(SDL_CONTROLLER_AXIS_RIGHTY);
    return s;
}

// ---- In the game
// The part of the game that takes commands now, as the game numbers them. While it asks for none (movies, loading) buttons are keys.
static PadContext context = IN_NOTHING;
static u32 asked;                       // when the game last asked for commands
static PadSettings settings;
static PadState now;
static std::vector<std::pair<int, bool>> commands;      // begun or ended, for the next time the game asks
static int held[PAD_BUTTONS];           // what each button did, to be undone: 0, a key, MOUSE + button, COMMAND + its number, or SLOT + it
constexpr int MOUSE = 0x10000, COMMAND = 0x20000, SLOT = 0x40000;

// The seven slots of the actions hold a list each: abilities, powers, things. With the mouse their arrows choose in it, with the
// keyboard Shift and the number of the slot. Here a button held down goes to the next one again and again, and a short press,
// when it ends, uses the one shown. Where there is nothing to choose, the button acts at once
constexpr u32 HOLD = 400, REPEAT = 450, SHOW = 1800;        // milliseconds
constexpr u32 TARGET = 0xbc, SLOT_SIZE = 0x71c, NEXT_OWN = 0x688820, NEXT_TARGET = 0x6865b0, LOWER_ARROW = 0x54c;
static struct { u32 next; bool changed; } slots[PAD_BUTTONS];
static u32 lit, lit_until;              // the arrow shown as under the mouse: the game then writes the name of what was chosen

static u32 main_panel() {
    u32 p = *at<u32>(0x7a39fc);
    for (u32 offset : {4u, 4u, 0x40u, 0x90u}) if (p) p = *at<u32>(p + offset);
    return p;
}
static int own_slot(int command) { return command == 232 ? 0 : command == 234 ? 1 : command == 238 ? 2 : command == 236 ? 3 : -1; }
static int target_slot(int command) { return command == 226 || command == 228 || command == 230 ? (command - 226) / 2 : -1; }
bool pad_can_choose(int command) {      // the slot of this command has more than one thing
    const u32 m = main_panel();
    if (!m) return false;
    if (const int i = own_slot(command); i >= 0) return *at<i32>(m + 0x78 + 12 * u32(i)) > 1;
    const int i = target_slot(command);
    return i >= 0 && *at<u8>(m + TARGET + 0x1aec) & 1 && *at<i32>(m + TARGET + 4 + 12 * u32(i)) > 1;
}
bool pad_choosing() { return lit != 0; }
static void unlight() { if (lit) *at<u32>(lit) &= ~1u; lit = 0; }
static void choose_next(int command) {
    const u32 m = main_panel();
    const int own = own_slot(command);
    const u32 i = u32(own >= 0 ? own : target_slot(command));
    unlight();
    if (own >= 0) { call_method(guest_function(NEXT_OWN), m, i); *at<u32>(m + 0x1bc4) = i; }
    else { call_method(guest_function(NEXT_TARGET), m + TARGET, i); *at<u8>(m + TARGET + 0x1aeb) = u8(i); }
    lit = (own >= 0 ? m + 0x772c : m + TARGET + 0x54) + SLOT_SIZE * i + LOWER_ARROW + 0x44;
    *at<u32>(lit) |= 1; lit_until = SDL_GetTicks() + SHOW;
}
static void slots_held() {              // while the game asks for its commands
    const u32 time = SDL_GetTicks();
    if (lit && i32(time - lit_until) >= 0) unlight();
    for (int b = 0; b < PAD_BUTTONS; b++) if (held[b] >= SLOT && i32(time - slots[b].next) >= 0 && pad_can_choose(held[b] - SLOT)) {
        choose_next(held[b] - SLOT);
        slots[b] = {time + REPEAT, true};
    }
}

static void dead_zone(float *stick) {   // round, and with the rest from 0 to 1
    const float length = std::hypot(stick[0], stick[1]), zone = settings.dead_zone / 100.0f;
    const float scale = length <= zone ? 0 : (std::min(length, 1.0f) - zone) / (1 - zone) / length;
    stick[0] *= scale; stick[1] *= scale;
}
static void press(int b, int what) {
    if (what >= COMMAND && pad_can_choose(what - COMMAND)) { held[b] = what - COMMAND + SLOT; slots[b] = {SDL_GetTicks() + HOLD, false}; return; }
    held[b] = what;
    if (what >= COMMAND) commands.push_back({what - COMMAND, true});
    else if (what >= MOUSE) input_button(what - MOUSE, true); else input_key(what, true);
}
static void release(int b) {
    const int what = held[b];
    held[b] = 0;
    if (!what) return;
    if (what >= SLOT) { if (!slots[b].changed) for (bool begun : {true, false}) commands.push_back({what - SLOT, begun}); }
    else if (what >= COMMAND) commands.push_back({what - COMMAND, false});
    else if (what >= MOUSE) input_button(what - MOUSE, false); else input_key(what, false);
}

static u32 menu_command;                // the last arrow or A, for the box of a name, where the game takes neither
static bool in_use;                     // rather than the keyboard and the mouse
void pad_put_down() { in_use = false; }
static bool pointing;                   // with the right stick
void pad_arrow_gone() { pointing = false; }
bool pad_hides_arrow() { return settings.enabled && in_use && open_now && !pointing; }
const PadSettings &pad_settings() {
    static bool started = false;
    if (!started) { settings.read(); started = true; }
    return settings;
}
PadShown pad_shown() {
    PadShown s;
    s.on = pad_settings().enabled && settings.prompts && in_use && open_now; s.second = now.button[PAD_LB]; s.context = context;
    s.labels = settings.labels == PAD_AUTO ? pad_type() : PadLabels(settings.labels);
    return s;
}

void pad_poll(bool active) {
    pad_settings();
    if (!settings.enabled) return;
    const PadState before = now;
    now = pad_read();
    if (!active || !now.connected) { now = PadState{}; for (int &h : held) if (h >= SLOT) h = 0; }       // this is not the player's release
    if (settings.swap_sticks) { std::swap(now.left[0], now.right[0]); std::swap(now.left[1], now.right[1]); }
    dead_zone(now.left); dead_zone(now.right);
    if (std::any_of(now.button, now.button + PAD_BUTTONS, [](bool b) { return b; }) || now.left[0] || now.left[1] || now.right[0] || now.right[1]) in_use = true;
    const u32 time = SDL_GetTicks();
    if (time - asked > 300) context = IN_NOTHING;
    const bool second = now.button[PAD_LB], playing = context == IN_PLAY || context == IN_FREELOOK;

    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (!now.button[b]) { if (before.button[b]) release(b); continue; }
        if (before.button[b]) continue;
        if (playing) {
            if (second && (b == PAD_RT || b == PAD_LT)) press(b, MOUSE + (b == PAD_LT));
            else if (b != PAD_LB) press(b, COMMAND + pad_actions[settings.actions[second][b]].id);
        } else if (context == IN_MINIGAME) {
            if (b == PAD_START || b == PAD_BACK) press(b, COMMAND + 253);
            else if (b == PAD_B) press(b, SDL_SCANCODE_ESCAPE);
            else if (b == PAD_A || b == PAD_X || b == PAD_RT || b == PAD_RB) press(b, COMMAND + 217);
        } else switch (b) {
            case PAD_A: press(b, SDL_SCANCODE_RETURN); menu_command = COMMAND_ACCEPT; break;
            case PAD_B: case PAD_START: press(b, SDL_SCANCODE_ESCAPE); break;
            case PAD_LB: press(b, COMMAND + 243); break;
            case PAD_RB: press(b, COMMAND + 244); break;
            case PAD_X: press(b, COMMAND + 206); break;
            case PAD_RT: case PAD_R3: press(b, MOUSE); break;
            case PAD_LT: press(b, MOUSE + 1); break;
            default: break;
        }
    }

    // Arrows in menus and dialogues, again and again while held
    static int arrow = 0; static u32 again;
    int wanted = 0;
    if (!playing && context != IN_MINIGAME) {
        const float x = now.left[0], y = now.left[1];
        const bool side = std::fabs(x) > std::fabs(y);
        wanted = now.button[PAD_UP] || (!side && y < -0.5f) ? SDL_SCANCODE_UP : now.button[PAD_DOWN] || (!side && y > 0.5f) ? SDL_SCANCODE_DOWN
               : now.button[PAD_LEFT] || (side && x < -0.5f) ? SDL_SCANCODE_LEFT : now.button[PAD_RIGHT] || (side && x > 0.5f) ? SDL_SCANCODE_RIGHT : 0;
    }
    if (wanted != arrow) {
        if (arrow) input_key(arrow, false);
        if (wanted) { pointing = false; input_park(); input_key(wanted, true); menu_command = wanted == SDL_SCANCODE_UP ? COMMAND_UP : wanted == SDL_SCANCODE_DOWN ? COMMAND_DOWN : wanted == SDL_SCANCODE_LEFT ? COMMAND_LEFT : COMMAND_RIGHT; }
        arrow = wanted; again = time + 400;
    } else if (arrow && i32(time - again) >= 0) { input_key(arrow, false); input_key(arrow, true); again = time + 110; }

    // The pointer: in menus, and in the game while the left shoulder button is held. In free look the mouse turns the head
    static u32 last; static float rest[2];
    if (playing && !second) pointing = false;
    const float seconds = std::min(time - last, 100u) / 1000.0f;
    last = time;
    if (context != IN_MINIGAME && (!playing || second || context == IN_FREELOOK)) {
        int move[2];
        for (int i = 0; i < 2; i++) {
            float v = now.right[i] * std::fabs(now.right[i]) * 700 * settings.sensitivity / 100 * seconds;
            if (context == IN_FREELOOK && (i ? settings.invert_y : settings.invert_x)) v = -v;
            rest[i] += v; move[i] = int(rest[i]); rest[i] -= float(move[i]);
        }
        if (move[0] || move[1]) {
            const bool pointer = !(context == IN_FREELOOK && !second);
            pointing = pointing || pointer;
            input_motion(move[0], move[1], pointer);
        }
    }
}

static u32 inner(u32 input) { return at<u32>(input)[1]; }

// float CExoInput::GetAxis(command, context)
static void get_axis(Guest &g) {
    const u32 *a = at<u32>(g.esp), back = a[0], command = a[1], where = a[2], self = g.ecx;
    const u32 sp = g.esp;
    call_method(guest_function(0x5e23c0), inner(self), command, where);
    float v;                                                    // x87: the program and only it uses these registers
    __asm__ volatile("fstps %0" : "=m"(v) : : "st");
    const bool pointer = now.button[PAD_LB];
    const float turn = pointer ? 0 : now.right[0] * (settings.invert_x ? -1 : 1) * float(settings.sensitivity) / 100;
    const bool minigame = where == IN_MINIGAME;
    switch (command) {
        case 0x118: v += now.left[1]; break;             // forward is negative
        case 0x119: v += now.left[0]; break;
        case 0x11c: v += turn; break;
        case 0x11a: case 0x11d: if (minigame) v += now.left[1]; break;
        case 0x11b: case 0x11e: if (minigame) v += now.left[0]; break;
        default: break;
    }
    if (command != 0x11c) v = std::clamp(v, -1.0f, 1.0f);
    g.eip = back; g.esp = sp + 12;
    __asm__ volatile("flds %0" : : "m"(v));
}

// The commands since the last time: { list, count, room } of { value, time, sequence, command object }
static void get_events(Guest &g) {
    const u32 *a = at<u32>(g.esp), back = a[0], list = a[1], count = a[2], where = a[3], self = inner(g.ecx);
    const u32 sp = g.esp;
    call_method(guest_function(0x5e24e0), self, list, count, where);
    if (where == IN_MENU || where == IN_DIALOG) { navigate_after(); if (menu_command) navigate_typing(menu_command); }
    menu_command = 0;
    context = where < IN_NOTHING ? PadContext(where) : IN_NOTHING; asked = SDL_GetTicks();
    for (auto [id, begun] : commands) {
        if (!id || where >= IN_NOTHING || u32(id) >= at<u32>(self + 0x12c)[0] || !u32(call_method(guest_function(0x5e0d80), self, u32(id), where))) continue;
        u32 *l = at<u32>(list);
        if (l[1] >= l[2]) call_method(guest_function(0x5e0410), list, l[2] ? l[2] * 2 : 16);
        u32 *e = at<u32>(l[0] + 16 * l[1]++);
        e[0] = begun; e[1] = asked; e[2] = 0; e[3] = at<u32>(at<u32>(self + 0x128)[0])[id];
        ++*at<u32>(count); ++*at<u32>(self + 0x150);
    }
    commands.clear();
    if (where == IN_PLAY || where == IN_FREELOOK) slots_held();
    if (where == IN_MENU || where == IN_DIALOG) {
        const u32 *l = at<u32>(list), *known = at<u32>(at<u32>(self + 0x128)[0]);
        for (u32 i = 0; i < l[1]; i++) {
            u32 *e = at<u32>(l[0] + 16 * i);
            const u32 *id = std::find(known + COMMAND_ACCEPT, known + COMMAND_ACCEPT_TOO + 1, e[3]);
            if (!e[0] || id - known > COMMAND_ACCEPT_TOO || id - known == 186) continue;
            if (navigate_before(u32(id - known))) e[0] = 0;
            break;
        }
    }
    g.eax = list; g.eip = back; g.esp = sp + 16;
}
static const Replacement list[] = { {0x5df4d0, "GetAxis", get_axis}, {0x5df6b0, "GetEvents", get_events} };
static Replacements replacements(list, std::size(list));
