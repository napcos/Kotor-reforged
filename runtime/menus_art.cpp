// The pictures of the menus. Some have a name of the game, so every panel that uses them changes, also the ones that keep
// their places: frames, bars at the side of lists, arrows, letters, and what is behind it all.
#include "drawing.hpp"
#include "hud.hpp"
#include "menus.hpp"

namespace {
constexpr Color FILL{0.035f, 0.055f, 0.085f, 0.88f}, INNER{0.02f, 0.03f, 0.05f, 0.9f}, EDGE{0.13f, 0.24f, 0.36f}, BRIGHT{0.25f, 0.68f, 1.0f}, LIT{0.08f, 0.27f, 0.44f, 0.95f}, PALE{0.90f, 0.95f, 1.0f}, SOFT{0.42f, 0.60f, 0.78f}, NOTICE{0.03f, 0.05f, 0.08f, 0.97f};
// A frame is a corner (above on the left), an edge (above) and what is inside: the game turns them for the other sides
void frame_parts(const std::string &folder, const std::string &c, const std::string &e, const std::string &f, Color fill, Color edge, float size, float s, float thick = 1.2f, float inset = 0) {
    const float in = inset + thick / 2 + 0.2f;
    auto body = [&](Point p) { return box(p, in, in, 200, 200, size - inset - 0.5f); };
    { Picture p(size, size, s); p.shape(fill, body); p.shape(edge, [&](Point q) { return ring(body(q), thick / 2); }); p.save(folder, c.c_str()); }
    { Picture p(size, size, s); p.shape(fill, [&](Point q) { return in - q.y; }); p.shape(edge, [&](Point q) { return std::fabs(q.y - in) - thick / 2; }); p.save(folder, e.c_str()); }
    if (!f.empty()) { Picture p(8, 8, 1); p.shape(fill, [](Point) { return -9.f; }); p.save(folder, f.c_str()); }
}
}

void menus_draw(const std::string &folder, float s) {
    auto parts = [&](const char *kind, Color fill, Color edge, float size = 8) { const std::string n = std::string("rfm_") + kind; frame_parts(folder, n + "c", n + "e", n + "f", fill, edge, size, s); };
    parts("p", FILL, EDGE); parts("q", INNER, SOFT); parts("s", INNER, faint(PALE, 0.28f)); parts("g", {0.02f, 0.04f, 0.07f, 0.58f}, EDGE);
    // Behind everything: dark, lighter above, with a glow in the middle
    {
        Picture p(512, 512, 1);
        for (int y = 0; y < p.h; y++) for (int x = 0; x < p.w; x++) {
            const float u = float(x) / 511 - 0.5f, v = float(y) / 511, glow = std::exp(-(u * u * 5 + (v - 0.2f) * (v - 0.2f) * 4));
            const float grain = float((x * 7919 + y * 104729) % 97) / 97 / 255;          // against stripes
            float *c = &p.c[(size_t(y) * p.w + x) * 4];
            c[0] = 0.016f + 0.045f * glow + grain; c[1] = 0.026f + 0.090f * glow + grain; c[2] = 0.045f + 0.150f * glow + grain; c[3] = 1;
        }
        for (const char *n : {"800x600back", "1024x768back", "1280x960back", "1280x1024back", "1600x1200back", "800x600store", "1600x1200store"}) p.save(folder, n);
    }
    // Of the game
    frame_parts(folder, "boxline1", "boxline2", "", faint(EDGE, 0), EDGE, 6, s); frame_parts(folder, "boxline3", "boxline4", "", faint(BRIGHT, 0.12f), BRIGHT, 6, s);
    frame_parts(folder, "border2", "border1", "", faint(EDGE, 0), EDGE, 4, s, 1);
    frame_parts(folder, "invent1", "invent2", "", faint(PALE, 0), faint(PALE, 0.55f), 14, s, 1.2f, 3); frame_parts(folder, "invent3", "invent4", "", faint(PALE, 0), PALE, 14, s, 1.5f, 3);
    frame_parts(folder, "border2a", "border1a", "", faint(EDGE, 0), EDGE, 4, s, 1); frame_parts(folder, "border2c", "border1c", "", faint(PALE, 0), PALE, 4, s, 1);
    frame_parts(folder, "boxline5", "boxline6", "", faint(BRIGHT, 0.12f), BRIGHT, 6, s, 1.8f); frame_parts(folder, "boxline7", "boxline8", "", faint(EDGE, 0), SOFT, 6, s, 1.8f);
    frame_parts(folder, "confirm5", "confirm6", "dialog3", NOTICE, SOFT, 16, s, 1.1f, 1);
    frame_parts(folder, "confirm1", "confirm2", "dialog2", NOTICE, SOFT, 16, s, 1.1f, 1);
    auto flat = [&](const char *name, Color k) { Picture p(8, 8, 1); p.shape(k, [](Point) { return -9.f; }); p.save(folder, name); };
    flat("lbl_wupgradeb1", INNER); flat("lbl_wupgradeb2", INNER);
    flat("bluefill", SOFT); flat("dialog", {0.03f, 0.05f, 0.08f, 0.97f});
    { Picture p(16, 16, s); p.shape(SOFT, [](Point q) { return std::min(line(q, {4, 10.5f}, {8, 6}, 1), line(q, {8, 6}, {12, 10.5f}, 1)); }); p.save(folder, "uparrow"); }
    for (int lit = 0; lit < 2; lit++) {
        Picture p(32, 32, s); p.shape(lit ? PALE : BRIGHT, [](Point q) { return std::min(line(q, {19, 8}, {12, 16}, 1.5f), line(q, {12, 16}, {19, 24}, 1.5f)); });
        p.save(folder, lit ? "rfm_prevh" : "rfm_prev"); p.save(folder, lit ? "cyclearrow2" : "cyclearrow1");
    }
    for (int lit = 0; lit < 2; lit++) for (int down = 0; down < 2; down++) {
        Picture p(26, 26, s); const float a = down ? 10 : 16, b = down ? 16 : 10;
        p.shape(lit ? PALE : BRIGHT, [&](Point q) { return std::min(line(q, {7, a}, {13, b}, 1.3f), line(q, {13, b}, {19, a}, 1.3f)); });
        p.save(folder, (std::string("rfm_") + (down ? "down" : "up") + (lit ? "h" : "")).c_str());
    }
    for (const char *n : {"scr_def_nn", "scr_def_sn", "scr_def_nc", "scr_def_sc", "lbl_c_topl", "lbl_c_topm", "lbl_lvluppnl", "lbl_quickpnl", "lbl_custpnl", "lbl_cg_mcgtopl", "lbl_cg_mcgtopm", "lbl_cg_mcgtopr", "lbl_qorcpnl", "lbl_cg_porttl", "lbl_cg_porttm", "lbl_cg_porttr", "lbl_cg_portbb", "lbl_cg_portar"}) flat(n, faint(PALE, 0));         // only parts of the old frames
    // How much of something: a line, brighter when it is chosen, and what moves along it
    for (int lit = 0; lit < 2; lit++) {
        Picture p(256, 32, s); p.shape(lit ? LIT : INNER, [](Point q) { return box(q, 1, 10, 254, 12, 6); });
        p.shape(lit ? BRIGHT : EDGE, [](Point q) { return ring(box(q, 1, 10, 254, 12, 6), 0.7f); }); p.shape(lit ? PALE : SOFT, [](Point q) { return box(q, 8, 15, 240, 2, 1); });
        p.save(folder, lit ? "lbl_optslider2" : "lbl_optslider");
    }
    { Picture p(8, 32, s); p.shape(PALE, [](Point q) { return box(q, 1, 3, 6, 26, 3); }); p.save(folder, "lbl_optslidera"); }
    for (int right = 0; right < 2; right++) {
        Picture p(32, 32, s); const float a = right ? 12 : 20, b = right ? 20 : 12;
        p.shape(BRIGHT, [&](Point q) { return std::min(line(q, {a, 8}, {b, 16}, 1.5f), line(q, {b, 16}, {a, 24}, 1.5f)); }); p.save(folder, right ? "lbl_rightminus" : "lbl_leftplus");
    }
    for (int lit = 0; lit < 2; lit++) {         // around the number of a step
        Picture p(32, 32, s); p.shape(lit ? LIT : INNER, [](Point q) { return circle(q, 16, 16, 11.5f); }); p.shape(lit ? BRIGHT : EDGE, [](Point q) { return ring(circle(q, 16, 16, 11.5f), 0.7f); });
        p.save(folder, lit ? "lbl_cg_circ2" : "lbl_cg_circ1");
    }
    { Picture p(280, 150, s); p.shape(INNER, [](Point q) { return box(q, 4, 2, 256, 146, 8); }); p.shape(EDGE, [](Point q) { return ring(box(q, 4, 2, 256, 146, 8), 0.6f); }); p.save(folder, "lbl_qorcustbox"); }
    static const char *const turns[2][2] = {{"lbl_cg_portal", "lbl_cg_portala"}, {"lbl_cg_portaraa", "lbl_cg_portara"}};
    for (int right = 0; right < 2; right++) for (int lit = 0; lit < 2; lit++) {
        Picture p(27, 47, s); const float a = right ? 8 : 19, b = right ? 19 : 8;
        p.shape(lit ? PALE : BRIGHT, [&](Point q) { return std::min(line(q, {a, 10}, {b, 23.5f}, 2), line(q, {b, 23.5f}, {a, 37}, 2)); }); p.save(folder, turns[right][lit]);
    }
    // Yes or no; the game gives the colour
    for (int yes = 0; yes < 2; yes++) {
        Picture p(32, 32, s); p.shape(PALE, [](Point q) { return ring(box(q, 6, 6, 20, 20, 5), 0.9f); });
        if (yes) p.shape(PALE, [](Point q) { return std::min(line(q, {11, 16.5f}, {14.7f, 20.2f}, 1.4f), line(q, {14.7f, 20.2f}, {21.2f, 12.2f}, 1.4f)); });
        p.save(folder, yes ? "i_checkbox02" : "i_checkbox01");
    }
    // What has just happened: a quest, money, experience, the two sides, an object received or given; and a way to another place
    static const Icon news[] = {
        [](Point q) { return menu_icons[5](q); },
        [](Point q) { return std::min({ring(circle(q, 12, 12, 8.5f), 0.9f), box(q, 11.1f, 7.5f, 1.8f, 9, 0.9f), ring(box(q, 9, 9.2f, 6, 5.6f, 2), 0.7f)}); },
        [](Point q) { return menu_icons[3](q); },
        [](Point q) { return std::max(circle(q, 12, 12, 8.5f), -circle(q, 15.5f, 9.5f, 6.5f)); },
        [](Point q) { float d = circle(q, 12, 12, 4.4f); for (int i = 0; i < 8; i++) { const float a = float(i) * 0.7853982f; d = std::min(d, line(q, {12 + 7 * std::cos(a), 12 + 7 * std::sin(a)}, {12 + 9.2f * std::cos(a), 12 + 9.2f * std::sin(a)}, 0.8f)); } return d; },
        [](Point q) { return std::min({line(q, {12, 4}, {12, 13.5f}, 1), line(q, {8, 10}, {12, 14}, 1), line(q, {16, 10}, {12, 14}, 1), line(q, {4.5f, 14}, {4.5f, 19}, 1), line(q, {4.5f, 19}, {19.5f, 19}, 1), line(q, {19.5f, 19}, {19.5f, 14}, 1)}); },
        [](Point q) { return std::min({line(q, {12, 4}, {12, 14}, 1), line(q, {8, 8}, {12, 4}, 1), line(q, {16, 8}, {12, 4}, 1), line(q, {4.5f, 14}, {4.5f, 19}, 1), line(q, {4.5f, 19}, {19.5f, 19}, 1), line(q, {19.5f, 19}, {19.5f, 14}, 1)}); },
        [](Point q) { return std::min({line(q, {13, 4}, {19, 4}, 1), line(q, {19, 4}, {19, 20}, 1), line(q, {19, 20}, {13, 20}, 1), line(q, {4, 12}, {14, 12}, 1), line(q, {10, 8}, {14, 12}, 1), line(q, {10, 16}, {14, 12}, 1)}); }};
    static const struct { const char *name; Color k; } told[] = {{"lbl_iquest", BRIGHT}, {"lbl_icredits", {0.98f, 0.80f, 0.36f}}, {"lbl_iplotxp", BRIGHT}, {"lbl_idside", {0.95f, 0.30f, 0.26f}}, {"lbl_ilside", {0.55f, 0.85f, 1}}, {"lbl_ireceive", BRIGHT}, {"lbl_itaken", SOFT}, {"lbl_dindicon", BRIGHT}};
    for (size_t i = 0; i < std::size(told); i++) { Picture p(32, 32, s); draw_icon(p, news[i], told[i].k, 2, 2, 28); p.save(folder, told[i].name); }
    static const char *const names[8] = {"equ", "inv", "cha", "abi", "msg", "jou", "map", "opt"};
    for (int i = 0; i < 8; i++) for (int lit = 0; lit < 2; lit++) {
        Picture p(60, 40, s);
        if (lit) { p.shape(LIT, [](Point q) { return box(q, 1, 1, 58, 38, 6); }); p.shape(BRIGHT, [](Point q) { return box(q, 14, 36.2f, 32, 2.4f, 1.2f); }); }
        draw_icon(p, menu_icons[i], lit ? PALE : SOFT, 18, 7, 24);
        p.save(folder, (std::string("rfm_") + names[i] + (lit ? "h" : "")).c_str());
    }
    for (int lit = 0; lit < 2; lit++) { Picture p(66, 66, s); p.frame(lit ? LIT : INNER, lit ? BRIGHT : EDGE, 66, 66, 9); p.save(folder, lit ? "rfm_sloth" : "rfm_slot"); }
    {       // life and defence
        Picture p(48, 104, s);
        for (float y : {2.f, 54.f}) p.shape({0.05f, 0.09f, 0.14f, 0.95f}, [&](Point q) { return box(q, 1, y, 46, 48, 8); });
        p.shape({0.90f, 0.28f, 0.26f}, [](Point q) { return std::min(box(q, 20.5f, 14, 7, 24, 1.5f), box(q, 12, 22.5f, 24, 7, 1.5f)); });
        p.shape(BRIGHT, [](Point q) { return std::max(polygon(q, {{13, 67}, {24, 63}, {35, 67}, {35, 79}, {31, 88}, {24, 93}, {17, 88}, {13, 79}}), -polygon(q, {{24, 67}, {31.5f, 70}, {31.5f, 78.5f}, {28.5f, 85.5f}, {24, 89}})); });
        p.save(folder, "rfm_stats");
    }
    {       // from light to dark, with the shape that the pointer follows
        Picture p(68, 310, s);
        for (int y = 0; y < p.h; y++) for (int x = 0; x < p.w; x++) {
            const float v = float(y) / float(p.h), cover = std::clamp(0.5f - box({(float(x) + 0.5f) / s, (float(y) + 0.5f) / s}, 10, 2, 10, 306, 5) * s, 0.f, 1.f);
            const float k[3] = {0.25f + 0.65f * v, 0.68f - 0.50f * v, 1.0f - 0.82f * v};
            float *c = &p.c[(size_t(y) * p.w + x) * 4];
            for (int i = 0; i < 3; i++) c[i] = k[i] * cover;
            c[3] = cover;
        }
        p.save(folder, "rfm_align");
    }
    { Picture p(64, 64, s); p.shape(BRIGHT, [](Point q) { return ring(circle(q, 32, 32, 21), 0.7f); });
      p.shape(BRIGHT, [](Point q) { return polygon(q, {{32, 6}, {38, 32}, {32, 28}, {26, 32}}); }); p.shape(SOFT, [](Point q) { return polygon(q, {{32, 58}, {38, 32}, {32, 36}, {26, 32}}); }); p.save(folder, "rfm_north"); }
    frame_parts(folder, "rfm_rc", "rfm_re", "", faint(PALE, 0), faint(PALE, 0.55f), 6, s); frame_parts(folder, "rfm_lc", "rfm_le", "", faint(PALE, 0), PALE, 6, s, 1.4f);
    flat("rfm_row", faint(PALE, 0.03f)); flat("rfm_lit", faint(BRIGHT, 0.22f));
    // Around the picture of an object, tinted by the game; the later ones leave room for how many there are
    static const struct { const char *name; Color k; float room; bool wide; } hexes[] = {{"lbl_hex", BRIGHT, 0, false}, {"lbl_hex_2", PALE, 0, true}, {"lbl_hex_3", PALE, 0, false}, {"lbl_hex_4", BRIGHT, 20, false}, {"lbl_hex_5", PALE, 20, true}, {"lbl_hex_6", PALE, 20, false}, {"lbl_hex_7", PALE, 40, false}};
    for (const auto &i : hexes) {
        Picture p(64, 64, s * 0.8f);
        p.shape(i.k, [&](Point q) { const float d = ring(box(q, 7, 4, 50, 56, 9), i.wide ? 1.3f : 0.9f); return i.room > 0 ? std::max(d, -box(q, 57 - i.room, 42, 60, 60, 0)) : d; });
        p.save(folder, i.name);
    }
    // The buttons, one picture for each size: the game lets the light of one go up and down, but not of all its parts alike
    for (const auto &[w, h] : menu_buttons()) for (int lit = 0; lit < 2; lit++) {
        Picture p(float(w), float(h), s); p.frame(lit ? LIT : Color{0.05f, 0.09f, 0.14f, 0.95f}, lit ? BRIGHT : EDGE, float(w), float(h), std::min(8.f, float(h) / 3));
        p.save(folder, menu_button(w, h, lit).c_str());
    }
    // Letters
    draw_font(folder, "rfm_text", 17, 21, s); draw_font(folder, "rfm_title", 23, 28, s); draw_font(folder, "rfm_small", 14, 17, s);
    draw_font(folder, "dialogfont16x16", 14, 16, s); draw_font(folder, "fnt_d16x16", 15.5f, 19, s);
}
