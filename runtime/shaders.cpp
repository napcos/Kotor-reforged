#ifndef KOTOR_NO_VULKAN
#include "shaders.hpp"
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdlib>
#include <map>
#include <mutex>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>

static const char *uniforms = R"(#version 450
layout(set = 0, binding = 0, std140) uniform U {
    vec4 mv[4], mvp[4], nm[3], tm[24];
    vec4 lpos[8], lamb[8], ldif[8], lspc[8], latt[8];
    vec4 mamb, mdif, mspc, memi, scene;
    vec4 fogc, fogp, misc;
    vec4 envc[6], con[8];
} u;
)";

static std::string f(const char *format, ...) {
    char text[1024];
    va_list a; va_start(a, format); vsnprintf(text, sizeof text, format, a); va_end(a);
    return text;
}

// ---- Vertex programs
static std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static std::vector<std::string> split(const std::string &s, char by) {      // not inside braces
    std::vector<std::string> out(1);
    int depth = 0;
    for (char c : s) {
        depth += (c == '{') - (c == '}');
        if (c == by && !depth) out.emplace_back(); else out.back() += c;
    }
    for (std::string &p : out) p = trim(p);
    return out;
}
static const std::string vertex_out = R"(layout(location = 0) out vec4 v_color;
layout(location = 1) out vec4 v_secondary;
layout(location = 2) out float v_fog;
layout(location = 3) out vec4 v_tex[6];
invariant gl_Position;
void main() {
    vec4 r_pos = vec4(0, 0, 0, 1), r_color = vec4(1), r_secondary = vec4(0), r_fog = vec4(0), r_point = u.misc.zzzz, r_tex[8];
    for (int i = 0; i < 8; i++) r_tex[i] = vec4(0, 0, 0, 1);
)";
static const char *vertex_end = R"(
    v_color = clamp(r_color, 0.0, 1.0); v_secondary = clamp(r_secondary, 0.0, 1.0); v_fog = r_fog.x;
    for (int i = 0; i < 6; i++) v_tex[i] = r_tex[i];
    gl_Position = vec4(r_pos.xy, (r_pos.z + r_pos.w) * 0.5, r_pos.w);
    gl_PointSize = r_point.x;
}
)";
static std::string inputs(u32 used) {
    std::string s;
    for (int i = 0; i < SLOTS; i++) if (used >> i & 1) s += f("layout(location = %d) in vec4 a%d;\n", i, i);
    return s;
}

struct Arb {
    std::map<std::string, std::string> names;                   // the GLSL of a name
    struct Array { std::vector<std::string> items; std::string base; int first = 0; };
    std::map<std::string, Array> arrays;
    std::string body;
    u32 used = 0;

    [[noreturn]] void bad(const std::string &what) { throw "cannot translate: " + what; }
    static bool index(const std::string &s, const char *before, int &a, int &b) {
        size_t n = std::strlen(before);
        if (s.compare(0, n, before) || s.size() < n + 3 || s[n] != '[') return false;
        a = b = std::atoi(s.c_str() + n + 1);
        size_t two = s.find("..", n);
        if (two != std::string::npos) b = std::atoi(s.c_str() + two + 2);
        return true;
    }
    std::string attribute(int n) { if (n < 0 || n >= SLOTS) bad("attribute"); used |= 1u << n; return f("a%d", n); }
    std::vector<std::string> binding(const std::string &s) {    // empty when it is not one
        int a, b;
        std::vector<std::string> out;
        auto rows = [&](const char *name) { for (int i = 0; i < 4; i++) out.push_back(f("%s[%d]", name, i)); return out; };
        if (index(s, "program.env", a, b)) { for (int i = a; i <= b && i < 96; i++) out.push_back(f("p.env[%d]", i)); return out; }
        if (index(s, "program.local", a, b)) { for (int i = a; i <= b && i < 96; i++) out.push_back(f("p.local[%d]", i)); return out; }
        if (index(s, "state.matrix.mvp.row", a, b)) { for (int i = a; i <= b && i < 4; i++) out.push_back(f("u.mvp[%d]", i)); return out; }
        if (index(s, "state.matrix.modelview.row", a, b)) { for (int i = a; i <= b && i < 4; i++) out.push_back(f("u.mv[%d]", i)); return out; }
        if (s == "state.matrix.mvp") return rows("u.mvp");
        if (s == "state.matrix.modelview" || s == "state.matrix.modelview[0]") return rows("u.mv");
        if (s == "state.fog.params") return {"u.fogp"};
        if (s == "state.fog.color") return {"u.fogc"};
        if (s == "vertex.position") return {attribute(POSITION)};
        if (s == "vertex.weight") return {attribute(WEIGHT)};
        if (s == "vertex.normal") return {attribute(NORMAL)};
        if (s == "vertex.color" || s == "vertex.color.primary") return {attribute(COLOR)};
        if (s == "vertex.color.secondary") return {attribute(SECONDARY)};
        if (s == "vertex.fogcoord") return {attribute(FOG_COORD)};
        if (s == "vertex.texcoord") return {attribute(TEXCOORD)};
        if (index(s, "vertex.texcoord", a, b)) return {attribute(TEXCOORD + a)};
        if (index(s, "vertex.attrib", a, b)) return {attribute(a)};
        if (s == "result.position") return {"r_pos"};
        if (s == "result.color" || s == "result.color.primary") return {"r_color"};
        if (s == "result.color.secondary") return {"r_secondary"};
        if (s == "result.fogcoord") return {"r_fog"};
        if (s == "result.pointsize") return {"r_point"};
        if (s == "result.texcoord") return {"r_tex[0]"};
        if (index(s, "result.texcoord", a, b) && a < 8) return {f("r_tex[%d]", a)};
        if (!s.empty() && s[0] == '{') {
            std::vector<std::string> v = split(s.substr(1, s.find('}') - 1), ',');
            const char *missing[] = {"0.0", "0.0", "0.0", "1.0"};
            for (size_t i = v.size(); i < 4; i++) v.push_back(missing[i]);
            return {"vec4(" + v[0] + "," + v[1] + "," + v[2] + "," + v[3] + ")"};
        }
        if (!s.empty() && (std::isdigit(u8(s[0])) || s[0] == '.')) return {"vec4(" + s + ")"};
        return out;
    }
    std::string base(const std::string &s) {                    // an operand with no sign and no swizzle; empty when unknown
        auto n = names.find(s);
        if (n != names.end()) return n->second;
        size_t b = s.find('[');
        if (b != std::string::npos) {
            auto a = arrays.find(trim(s.substr(0, b)));
            if (a != arrays.end()) {
                std::string in = trim(s.substr(b + 1, s.find(']') - b - 1));
                const Array &x = a->second;
                if (std::isdigit(u8(in[0]))) { size_t i = size_t(std::atoi(in.c_str())); if (i >= x.items.size()) bad(s); return x.items[i]; }
                if (x.base.empty()) bad(s + " by address");
                int more = 0;
                size_t sign = in.find_first_of("+-");
                if (sign != std::string::npos) { more = std::atoi(trim(in.substr(sign + 1)).c_str()); if (in[sign] == '-') more = -more; }
                std::string reg = trim(in.substr(0, sign));
                return f("%s[clamp(%s + %d, 0, 95)]", x.base.c_str(), reg.c_str(), x.first + more);
            }
        }
        std::vector<std::string> v = binding(s);
        return v.size() == 1 ? v[0] : "";
    }
    // Takes the letters off the end when what is before them is something known
    std::string cut(const std::string &s, std::string &letters) {
        size_t dot = s.rfind('.');
        if (dot != std::string::npos && s.find(']', dot) == std::string::npos) {
            std::string l = s.substr(dot + 1);
            if (!l.empty() && l.size() <= 4 && l.find_first_not_of("xyzwrgba") == std::string::npos) {
                std::string b = base(trim(s.substr(0, dot)));
                if (!b.empty()) {
                    for (char &c : l) if (const char *p = std::strchr("rgba", c)) c = "xyzw"[p - "rgba"];
                    letters = l; return b;
                }
            }
        }
        std::string b = base(s);
        if (b.empty()) bad(s);
        return b;
    }
    std::string source(std::string s) {
        bool minus = s[0] == '-';
        if (minus || s[0] == '+') s = trim(s.substr(1));
        std::string l, b = cut(s, l);
        if (l.size() == 1) l = std::string(4, l[0]);
        if (!l.empty()) b += "." + l;
        return minus ? "(-" + b + ")" : b;
    }
    void statement(const std::string &s) {
        size_t space = s.find_first_of(" \t\r\n");
        std::string word = s.substr(0, space), rest = space == std::string::npos ? "" : trim(s.substr(space));
        if (word == "OPTION") return;
        if (word == "TEMP") { for (const std::string &n : split(rest, ',')) { names[n] = "t_" + n; body += "    vec4 t_" + n + " = vec4(0);\n"; } return; }
        if (word == "ADDRESS") { for (const std::string &n : split(rest, ',')) body += "    ivec4 " + n + " = ivec4(0);\n"; return; }
        if (word == "PARAM" || word == "ATTRIB" || word == "ALIAS" || word == "OUTPUT") {
            size_t e = rest.find('=');
            if (e == std::string::npos) bad(s);
            std::string name = trim(rest.substr(0, e)), value = trim(rest.substr(e + 1));
            size_t b = name.find('[');
            if (b == std::string::npos) { std::string v = base(value); if (v.empty()) bad(s); names[name] = v; return; }
            Array a;
            for (const std::string &p : split(trim(value.substr(1, value.rfind('}') - 1)), ',')) {
                std::vector<std::string> v = binding(p);
                if (v.empty()) bad(p);
                a.items.insert(a.items.end(), v.begin(), v.end());
            }
            int from, to;
            std::string inner = trim(value.substr(1, value.rfind('}') - 1));
            if (index(inner, "program.env", from, to)) { a.base = "p.env"; a.first = from; }
            else if (index(inner, "program.local", from, to)) { a.base = "p.local"; a.first = from; }
            arrays[trim(name.substr(0, b))] = a;
            return;
        }
        std::vector<std::string> o = split(rest, ',');
        if (o.size() < 2) bad(s);
        if (word == "ARL") {
            std::string v = source(o[1]);
            body += "    " + o[0] + " = int(floor(" + v + (o[1].find('.') == std::string::npos ? ".x" : ".x") + "));\n";
            return;
        }
        std::string mask, to = cut(o[0], mask), a = source(o[1]), b = o.size() > 2 ? source(o[2]) : "", c = o.size() > 3 ? source(o[3]) : "", v;
        if (mask.empty()) mask = "xyzw";
        if (word == "MOV") v = a;
        else if (word == "ADD") v = a + " + " + b;
        else if (word == "SUB") v = a + " - " + b;
        else if (word == "MUL") v = a + " * " + b;
        else if (word == "MAD") v = a + " * " + b + " + " + c;
        else if (word == "MIN" || word == "MAX") v = (word == "MIN" ? "min(" : "max(") + a + ", " + b + ")";
        else if (word == "ABS" || word == "FRC" || word == "FLR") v = std::string(word == "ABS" ? "abs(" : word == "FRC" ? "fract(" : "floor(") + a + ")";
        else if (word == "DP3") v = "vec4(dot(" + a + ".xyz, " + b + ".xyz))";
        else if (word == "DP4") v = "vec4(dot(" + a + ", " + b + "))";
        else if (word == "DPH") v = "vec4(dot(vec4(" + a + ".xyz, 1.0), " + b + "))";
        else if (word == "RCP") v = "vec4(rcp(" + a + ".x))";
        else if (word == "RSQ") v = "vec4(inversesqrt(max(abs(" + a + ".x), 1e-30)))";
        else if (word == "EX2") v = "vec4(exp2(" + a + ".x))";
        else if (word == "LG2") v = "vec4(log2(max(abs(" + a + ".x), 1e-30)))";
        else if (word == "POW") v = "vec4(pow(" + a + ".x, " + b + ".x))";
        else if (word == "SGE") v = "vec4(greaterThanEqual(" + a + ", " + b + "))";
        else if (word == "SLT") v = "vec4(lessThan(" + a + ", " + b + "))";
        else if (word == "DST") v = "dst(" + a + ", " + b + ")";
        else if (word == "LIT") v = "lit(" + a + ")";
        else if (word == "XPD") v = "vec4(cross(" + a + ".xyz, " + b + ".xyz), 1.0)";
        else bad(s);
        body += "    " + to + "." + mask + " = (" + v + ")." + mask + ";\n";
    }
};

ProgramText vertex_program(const std::string &arb) {
    Arb a;
    ProgramText out;
    std::string s;
    size_t from = arb.compare(0, 10, "!!ARBvp1.0") ? 0 : 10;
    for (size_t i = from; i < arb.size(); i++) { if (arb[i] == '#') while (i < arb.size() && arb[i] != '\n') i++; if (i < arb.size()) s += arb[i]; }
    try {
        for (const std::string &p : split(s, ';')) if (!p.empty()) { if (p.compare(0, 3, "END") == 0) break; a.statement(p); }
    } catch (const std::string &e) { out.error = e; return out; }
    // ADDRESS registers have one part, x: A0.x is the name with its letter on a vector of integers
    out.attributes = a.used;
    out.glsl = std::string(uniforms) + "layout(set = 0, binding = 1, std140) uniform P { vec4 env[96], local[96]; } p;\n" + inputs(a.used) + R"(
float rcp(float x) { return 1.0 / (abs(x) < 1e-30 ? 1e-30 : x); }
vec4 dst(vec4 a, vec4 b) { return vec4(1.0, a.y * b.y, a.z, b.w); }
vec4 lit(vec4 a) { return vec4(1.0, max(a.x, 0.0), a.x > 0.0 ? pow(max(a.y, 0.0), clamp(a.w, -128.0, 128.0)) : 0.0, 1.0); }
)" + vertex_out + a.body + vertex_end;
    return out;
}

// ---- Fixed vertex processing
ProgramText vertex_fixed(const VertexKey &k) {
    ProgramText out;
    u32 used = 1u << POSITION | 1u << COLOR;
    std::string s = "    vec4 eye = vec4(dot(u.mv[0], a0), dot(u.mv[1], a0), dot(u.mv[2], a0), dot(u.mv[3], a0));\n"
                    "    r_pos = vec4(dot(u.mvp[0], a0), dot(u.mvp[1], a0), dot(u.mvp[2], a0), dot(u.mvp[3], a0));\n";
    bool normal = k.lighting;
    for (int i = 0; i < UNITS; i++) for (int c = 0; c < 4; c++) if (k.generate[i][c] >= 3) normal = true;
    if (normal) {
        used |= 1u << NORMAL;
        s += "    vec3 n = vec3(dot(u.nm[0].xyz, a2.xyz), dot(u.nm[1].xyz, a2.xyz), dot(u.nm[2].xyz, a2.xyz));\n";
        if (k.normalize) s += "    n *= inversesqrt(max(dot(n, n), 1e-30));\n";
        s += "    vec3 toward = normalize(eye.xyz), bounce = toward - 2.0 * dot(n, toward) * n;\n";
    }
    s += "    r_fog.x = " + std::string(k.fog_attribute ? (used |= 1u << FOG_COORD, "a5.x") : "abs(eye.z)") + ";\n";
    if (!k.lighting) s += "    r_color = a3;\n";
    else {
        // color_material: 0 off, 1 emission, 2 ambient, 3 diffuse, 4 specular, 5 ambient and diffuse
        s += f("    vec4 amb = %s, dif = %s, spc = %s, emi = %s;\n", k.color_material == 2 || k.color_material == 5 ? "a3" : "u.mamb",
               k.color_material == 3 || k.color_material == 5 ? "a3" : "u.mdif", k.color_material == 4 ? "a3" : "u.mspc", k.color_material == 1 ? "a3" : "u.memi");
        s += "    vec3 sum = emi.rgb + amb.rgb * u.scene.rgb;\n";
        for (int i = 0; i < LIGHTS; i++) if (k.lights >> i & 1)
            s += f("    { vec3 l = u.lpos[%d].xyz; float far = 1.0;\n"
                   "      if (u.lpos[%d].w != 0.0) { l = l / u.lpos[%d].w - eye.xyz; float d = length(l); far = 1.0 / dot(u.latt[%d].xyz, vec3(1.0, d, d * d)); }\n"
                   "      l *= inversesqrt(max(dot(l, l), 1e-30));\n"
                   "      float nl = max(dot(n, l), 0.0), nh = nl > 0.0 ? max(dot(n, normalize(l + vec3(0, 0, 1))), 0.0) : 0.0;\n"
                   "      sum += far * (amb.rgb * u.lamb[%d].rgb + nl * dif.rgb * u.ldif[%d].rgb + (nl > 0.0 ? (u.misc.y == 0.0 ? 1.0 : pow(nh, u.misc.y)) : 0.0) * spc.rgb * u.lspc[%d].rgb); }\n",
                   i, i, i, i, i, i, i);
        s += "    r_color = vec4(sum, dif.a);\n";
    }
    for (int i = 0; i < UNITS; i++) if (k.units >> i & 1) {
        used |= 1u << (TEXCOORD + i);
        s += f("    { vec4 t = a%d;\n", TEXCOORD + i);
        for (int c = 0; c < 4; c++) {
            char x = "xyzw"[c];
            switch (k.generate[i][c]) {
            case 1: s += f("      t.%c = %s;\n", x, c == 0 ? "a0.x" : c == 1 ? "a0.y" : "0.0"); break;     // the planes stay as they are at the start
            case 2: s += f("      t.%c = %s;\n", x, c == 0 ? "eye.x" : c == 1 ? "eye.y" : "0.0"); break;
            case 3: s += f("      t.%c = bounce.%c * 0.5 * inversesqrt(max(dot(bounce.xy, bounce.xy) + (bounce.z + 1.0) * (bounce.z + 1.0), 1e-30)) + 0.5;\n", x, x); break;
            case 4: if (c < 3) s += f("      t.%c = n.%c;\n", x, x); break;
            case 5: if (c < 3) s += f("      t.%c = bounce.%c;\n", x, x); break;
            }
        }
        if (k.matrices >> i & 1) s += f("      t = vec4(dot(u.tm[%d], t), dot(u.tm[%d], t), dot(u.tm[%d], t), dot(u.tm[%d], t));\n", i * 4, i * 4 + 1, i * 4 + 2, i * 4 + 3);
        s += f("      r_tex[%d] = t; }\n", i);
    }
    out.attributes = used;
    out.glsl = std::string(uniforms) + inputs(used) + vertex_out + s + vertex_end;
    return out;
}

// ---- Fragments
static std::string combine_source(u32 source, u32 operand, int unit, bool alpha) {
    std::string v = source == 0x1702 ? f("t%d", unit) : source == 0x8576 ? f("u.envc[%d]", unit) : source == 0x8577 ? "v_color" : source == 0x8578 ? "c"
                  : source >= 0x84c0 && source < 0x84c0 + UNITS ? f("t%d", source - 0x84c0) : "vec4(0)";
    if (alpha) return operand == 0x303 ? "(1.0 - " + v + ".a)" : v + ".a";
    switch (operand) {
    case 0x301: return "(1.0 - " + v + ".rgb)";
    case 0x302: return v + ".aaa";
    case 0x303: return "(1.0 - " + v + ".aaa)";
    default: return v + ".rgb";
    }
}
static std::string combine(u32 mode, const std::string &a, const std::string &b, const std::string &c, bool alpha) {
    const char *half = alpha ? "0.5" : "vec3(0.5)";
    switch (mode) {
    case 0x1e01: return a;
    case 0x104: return a + " + " + b;
    case 0x8574: return a + " + " + b + " - " + half;
    case 0x8575: return "mix(" + b + ", " + a + ", " + c + ")";
    case 0x84e7: return a + " - " + b;
    case 0x86ae: case 0x86af: return (alpha ? "4.0 * (" : "vec3(4.0 * dot(") + a + " - " + half + (alpha ? ") * (" : ", ") + b + " - " + half + (alpha ? ")" : "))");
    default: return a + " * " + b;
    }
}
static std::string ati_source(u32 source, u32 component, u32 modifier, bool alpha) {
    std::string v = source >= 0x8921 && source < 0x8921 + 6 ? f("r%d", source - 0x8921) : source >= 0x8941 && source < 0x8949 ? f("k%d", source - 0x8941)
                  : source == 0 ? "vec4(0)" : source == 1 ? "vec4(1)" : source == 0x8577 ? "v_color" : source == 0x896d ? "v_secondary" : "vec4(0)";
    const char *c = component == 0x1903 ? ".rrrr" : component == 0x1904 ? ".gggg" : component == 0x1905 ? ".bbbb" : component == 0x1906 ? ".aaaa" : alpha ? ".aaaa" : "";
    v += c;
    if (modifier & 2) v = "(1.0 - " + v + ")";
    if (modifier & 8) v = "(" + v + " - 0.5)";
    if (modifier & 1) v = "(2.0 * " + v + ")";
    if (modifier & 4) v = "(-" + v + ")";
    return v;
}
static std::string ati_value(const AtiStep &s, bool alpha) {
    std::string a[3];
    for (int i = 0; i < s.count; i++) a[i] = ati_source(s.a[i].source, s.a[i].component, s.a[i].modifier, alpha);
    std::string v;
    switch (s.op) {
    case 0x8961: v = a[0]; break;
    case 0x8963: v = a[0] + " + " + a[1]; break;
    case 0x8964: v = a[0] + " * " + a[1]; break;
    case 0x8965: v = a[0] + " - " + a[1]; break;
    case 0x8966: v = "vec4(dot(" + a[0] + ".rgb, " + a[1] + ".rgb))"; break;
    case 0x8967: v = "vec4(dot(" + a[0] + ", " + a[1] + "))"; break;
    case 0x8968: v = a[0] + " * " + a[1] + " + " + a[2]; break;
    case 0x8969: v = "mix(" + a[2] + ", " + a[1] + ", " + a[0] + ")"; break;
    case 0x896a: v = "mix(" + a[1] + ", " + a[0] + ", greaterThan(" + a[2] + ", vec4(0.5)))"; break;
    case 0x896b: v = "mix(" + a[1] + ", " + a[0] + ", greaterThanEqual(" + a[2] + ", vec4(0.0)))"; break;
    case 0x896c: v = "vec4(dot(" + a[0] + ".rg, " + a[1] + ".rg)) + " + a[2] + ".bbbb"; break;
    default: v = "vec4(0)"; note("ATI fragment shader: operation %x", s.op);
    }
    u32 m = s.modifier;
    const char *scale = m & 1 ? "2.0" : m & 2 ? "4.0" : m & 4 ? "8.0" : m & 8 ? "0.5" : m & 16 ? "0.25" : m & 32 ? "0.125" : nullptr;
    v = "(" + v + ")";
    if (scale) v += std::string(" * ") + scale;
    return m & 0x40 ? "clamp(" + v + ", 0.0, 1.0)" : "clamp(" + v + ", -8.0, 8.0)";
}
static std::string swizzled(const std::string &v, u32 swizzle) {
    switch (swizzle) {
    case 0x8977: return v + ".xyw";
    case 0x8978: return "vec3(" + v + ".xy / " + v + ".z, 1.0)";
    case 0x8979: return "vec3(" + v + ".xy / " + v + ".w, 1.0)";
    default: return v + ".xyz";
    }
}
std::string fragment_text(const FragmentKey &k, const AtiShader *ati) {
    std::string s = uniforms;
    s += "layout(location = 0) in vec4 v_color;\nlayout(location = 1) in vec4 v_secondary;\nlayout(location = 2) in float v_fog;\nlayout(location = 3) in vec4 v_tex[6];\nlayout(location = 0) out vec4 o;\n";
    for (int i = 0; i < UNITS; i++) if (k.unit[i].target) s += f("layout(set = 0, binding = %d) uniform sampler%s s%d;\n", 2 + i, k.unit[i].target == 0x8513 ? "Cube" : "2D", i);
    s += "void main() {\n    vec4 c = v_color;\n";
    if (ati) {
        for (int i = 0; i < 6; i++) s += f("    vec4 r%d = vec4(0);\n", i);
        for (int i = 0; i < 8; i++) s += f("    vec4 k%d = u.con[%d];\n", i, i);
        for (size_t i = 0; i < ati->steps.size(); i++) {
            const AtiStep &x = ati->steps[i];
            int d = int(x.dst - 0x8921);
            if (x.kind == AtiStep::PASS || x.kind == AtiStep::SAMPLE) {
                std::string from = x.op >= 0x84c0 && x.op < 0x84c0 + UNITS ? f("v_tex[%d]", x.op - 0x84c0) : f("r%d", x.op - 0x8921);
                from = swizzled(from, x.modifier);
                if (x.kind == AtiStep::PASS) s += f("    r%d = vec4(%s, 1.0);\n", d, from.c_str());
                else if (!k.unit[d].target) s += f("    r%d = vec4(0, 0, 0, 1);\n", d);
                else s += f("    r%d = texture(s%d, (%s)%s);\n", d, d, from.c_str(), k.unit[d].target == 0x8513 ? "" : ".xy");
                continue;
            }
            // A colour instruction and the alpha one after it happen at the same time
            const AtiStep *pair = x.kind == AtiStep::COLOR && i + 1 < ati->steps.size() && ati->steps[i + 1].kind == AtiStep::ALPHA ? &ati->steps[i + 1] : nullptr;
            s += "    { vec4 v = " + ati_value(x, x.kind == AtiStep::ALPHA) + ";";
            if (pair) s += " float w = (" + ati_value(*pair, true) + ").a;";
            if (x.kind == AtiStep::ALPHA) s += f(" r%d.a = v.a;", d);
            else {
                std::string mask = x.mask ? std::string(x.mask & 1 ? "r" : "") + (x.mask & 2 ? "g" : "") + (x.mask & 4 ? "b" : "") : "rgb";
                s += f(" r%d.%s = v.%s;", d, mask.c_str(), mask.c_str());
                if (x.op == 0x8967 && !pair) s += f(" r%d.a = v.a;", d);
            }
            if (pair) { s += f(" r%d.a = w;", pair->dst - 0x8921); i++; }
            s += " }\n";
        }
        s += "    c = r0;\n";
    } else {
        for (int i = 0; i < UNITS; i++) if (k.unit[i].target)
            s += k.unit[i].target == 0x8513 ? f("    vec4 t%d = texture(s%d, v_tex[%d].xyz);\n", i, i, i) : f("    vec4 t%d = texture(s%d, v_tex[%d].xy / v_tex[%d].w);\n", i, i, i, i);
            else s += f("    vec4 t%d = vec4(0, 0, 0, 1);\n", i);
        for (int i = 0; i < UNITS; i++) if (k.unit[i].target) {
            const FragmentKey::Unit &n = k.unit[i];
            switch (n.mode) {
            case 0x1e01: s += f("    c = t%d;\n", i); break;
            case 0x104: s += f("    c = vec4(c.rgb + t%d.rgb, c.a * t%d.a);\n", i, i); break;
            case 0x2101: s += f("    c.rgb = mix(c.rgb, t%d.rgb, t%d.a);\n", i, i); break;
            case 0xbe2: s += f("    c = vec4(mix(c.rgb, u.envc[%d].rgb, t%d.rgb), c.a * t%d.a);\n", i, i, i); break;
            case 0x8570: {
                std::string r[3], a[3];
                for (int j = 0; j < 3; j++) { r[j] = combine_source(n.source_rgb[j], n.operand_rgb[j], i, false); a[j] = combine_source(n.source_alpha[j], n.operand_alpha[j], i, true); }
                s += f("    c = vec4((%s) * %d.0, (%s) * %d.0);\n", combine(n.rgb, r[0], r[1], r[2], false).c_str(), n.scale_rgb, combine(n.alpha, a[0], a[1], a[2], true).c_str(), n.scale_alpha);
                break; }
            default: s += f("    c *= t%d;\n", i);
            }
            s += "    c = clamp(c, 0.0, 1.0);\n";
        }
        if (k.secondary) s += "    c.rgb += v_secondary.rgb;\n";
    }
    s += "    c = clamp(c, 0.0, 1.0);\n";
    if (k.alpha_test) {
        static const char *test[] = {"false", "c.a < u.misc.x", "c.a == u.misc.x", "c.a <= u.misc.x", "c.a > u.misc.x", "c.a != u.misc.x", "c.a >= u.misc.x", "true"};
        s += f("    if (!(%s)) discard;\n", test[k.alpha_test & 7]);
    }
    if (k.fog) s += f("    c.rgb = mix(u.fogc.rgb, c.rgb, clamp(%s, 0.0, 1.0));\n",
        k.fog == 0x2601 ? "(u.fogp.z - v_fog) * u.fogp.w" : k.fog == 0x800 ? "exp(-u.fogp.x * v_fog)" : "exp(-u.fogp.x * u.fogp.x * v_fog * v_fog)");
    return s + "    o = c;\n}\n";
}

std::vector<u32> compile_for(const std::string &glsl, u32 wanted) {       // a VkShaderStageFlagBits
    static bool started = glslang::InitializeProcess();
    (void)started;
    const EShLanguage stage = wanted == 1 ? EShLangVertex : wanted == 0x20 ? EShLangCompute : EShLangFragment;
    glslang::TShader shader(stage);
    const char *text = glsl.c_str();
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, stage == EShLangCompute ? glslang::EShTargetSpv_1_4 : glslang::EShTargetSpv_1_3);     // rays need 1.4
    const EShMessages rules = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
    glslang::TProgram program;
    std::vector<u32> out;
    if (!shader.parse(GetDefaultResources(), 450, false, rules)) { note("%s\n%s", glsl.c_str(), shader.getInfoLog()); return out; }
    program.addShader(&shader);
    if (!program.link(rules)) { note("%s\n%s", glsl.c_str(), program.getInfoLog()); return out; }
    glslang::GlslangToSpv(*program.getIntermediate(stage), out);
    return out;
}
std::vector<u32> compile(const std::string &glsl, bool vertex) { return compile_for(glsl, vertex ? 1 : 0x10); }
#endif
