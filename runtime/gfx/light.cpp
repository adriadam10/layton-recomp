// The engine's lights: read from its state when it draws, and their part of the material's fragment shader.
//
// Layouts: docs/engine-graphics.md, "Light and fog". The formulas are the ones the engine's materials were made for,
// from 3dsrecomp's fsgen.cpp (EUPL-1.2, the base of this port).
#include <algorithm>
#include <cstring>

#include "gfx/draw.h"
#include "rt.h"

namespace gfx {
namespace {
constexpr u32 kState = 0x39FAF0 + 0x252C, kTablesInUse = 0x39FAF0 + 0x300;
// the engine's numbers for its tables: one for each use, then one for each light's spot and distance
enum Table { kD0, kD1, kFresnel, kBlue, kGreen, kRed, kSpot, kDistance = kSpot + kLights };
// what looks up a table, in the order the material keeps its options
enum Use { D0, D1, SP, FR, RR, RG, RB };
constexpr int kTableOf[7] = {kD0, kD1, kSpot, kFresnel, kRed, kGreen, kBlue};

float f32(u32 a) {
    float v;
    memcpy(&v, gptr(a), 4);
    return v;
}

// which tables each kind of light has
bool has(u8 kind, int use) {
    switch (use) {
    case D0: return kind != 1;
    case D1: return kind != 0 && kind != 1 && kind != 5;
    case SP: return kind != 2 && kind != 3;
    case FR: return kind != 0 && kind != 2 && kind != 4;
    case RR: return kind != 3;
    default: return kind == 4 || kind == 5 || kind == 8;
    }
}

// the tables a draw brings, in the order both sides know them by
std::vector<int> tables(const Lighting &k) {
    std::vector<int> out;
    for (int i = 0; i < 7; i++)
        if (i != SP && k.uses[i]) out.push_back(kTableOf[i]);
    for (int i = 0; i < kLights; i++) {
        if (k.lights[i].on && k.lights[i].spot) out.push_back(kSpot + i);
        if (k.lights[i].on && k.lights[i].distance) out.push_back(kDistance + i);
    }
    return out;
}

void read_material(u32 material, Lighting &k, LightData &v) {
    const u32 options = material + 0x28;
    const u8 flags = r8(options);
    k.kind = flags & 15;
    const bool reflection = flags & 0x80;
    const bool wanted[7] = {(flags & 0x20) != 0, (flags & 0x40) != 0, true, r8(material + 0x21) != 0,
                            reflection, reflection, reflection};
    static const float scales[8] = {1, 2, 4, 8, 1, 1, 0.25f, 0.5f};
    for (int i = 0; i < 7; i++) {
        k.uses[i] = wanted[i] && has(k.kind, i);
        k.absolute[i] = r8(options + 1 + i) != 0;
        k.input[i] = r8(options + 8 + i) & 7;
        v.scale[i] = scales[r8(options + 0xF + i) & 7];
    }
    k.shadow_texture = r8(material + 0x18) & 3, k.shadow_invert = r8(material + 0x19) != 0;
    k.shadow_first = r8(material + 0x1A) != 0, k.shadow_second = r8(material + 0x1B) != 0;
    k.shadow_alpha = r8(material + 0x1C) != 0;
    k.bump_keep_z = r8(material + 0x1D) == 0, k.bump_texture = r8(material + 0x1E) & 3, k.bump = r8(material + 0x1F) & 3;
    k.clamp_highlights = r8(material + 0x20) != 0;
    k.fresnel_to = r8(material + 0x21) & 3;
}
}  // namespace

void lighting(Draw &d) {
    const u32 material = r32(kState + 0x264);
    Lighting &k = d.combiner.light;
    LightData &v = d.light;
    if (!material || !r8(kState + 0x280)) return;
    for (int i = 0; i < kLights; i++)
        if (r16(kState + 0x290 + 0x68 * i + 0x4E)) k.on = k.lights[i].on = 1;
    if (!k.on) return;
    read_material(material, k, v);
    // the material's colours are bytes, blue first
    const auto by = [&](u32 light, u32 colour, int c) {
        return std::clamp(f32(light + 4 * c) * (r8(material + colour + 2 - c) / 255.0f), 0.0f, 1.0f);
    };
    for (int c = 0; c < 3; c++) v.ambient[c] = std::min(r8(material + 0xE + 2 - c) / 255.0f + by(kState + 0x284, 8, c), 1.0f);
    for (int i = 0; i < kLights; i++) {
        LightKind &t = k.lights[i];
        if (!t.on) continue;
        const u32 l = kState + 0x290 + 0x68 * i;
        LightValues &o = v.lights[i];
        t.directional = f32(l + 0x3C) == 0;
        t.spot = r16(l + 0x4C) != 0 && k.uses[SP], t.distance = r32(l + 0x54) != 0, t.shadow = r8(l + 0x64) != 0;
        t.geometry0 = r8(l + 0x65) != 0, t.geometry1 = r8(l + 0x66) != 0, t.two_sided = r8(l + 0x67) != 0;
        for (int c = 0; c < 3; c++) {
            o.ambient[c] = by(l, 8, c), o.diffuse[c] = by(l + 0xC, 0xB, c);
            o.specular0[c] = by(l + 0x18, 0x11, c), o.specular1[c] = by(l + 0x24, 0x14, c);
            o.position[c] = f32(l + 0x30 + 4 * c), o.spot[c] = -f32(l + 0x40 + 4 * c);
        }
        o.distance[0] = f32(l + 0x60), o.distance[1] = f32(l + 0x5C);  // scale, bias
    }
    for (int t : tables(k)) {
        const u32 o = r32(kTablesInUse + 4 * t);
        for (int i = 0; i < 256; i++) {
            d.light_tables.push_back(o ? std::clamp(f32(o + 4 + 4 * i), 0.0f, 1.0f) : 1.0f);
            d.light_tables.push_back(o ? std::clamp(f32(o + 0x404 + 4 * i), -1.0f, 1.0f) : 0.0f);
        }
    }
}

const char *light_declarations() {
    return R"(layout(location = 4) in vec4 in_normal;
layout(location = 5) in vec4 in_tangent;
layout(location = 6) in vec4 in_view;
struct Light { vec4 ambient, diffuse, specular0, specular1, position, spot, distance; };
layout(set = 0, binding = 5, std430) readonly buffer Lights { vec4 ambient; float scale[8]; Light lights[8]; vec2 tables[]; } l;
vec3 unit(vec3 v) { const float n = length(v); return n > 0.0 ? v / n : v; }
float table_at(int t, int i, float rest) { const vec2 e = l.tables[t * 256 + i]; return e.x + e.y * rest; }
float table(int t, float v) { v = max(v, 0.0) * 256.0; const int i = min(int(v), 255); return table_at(t, i, v - float(i)); }
float table_abs(int t, float v) { return table(t, abs(v)); }
// from -1 to 1: the second half of the table is the negative one
float table_signed(int t, float v) { v *= 128.0; const int i = int(clamp(floor(v), -128.0, 127.0)); return table_at(t, i & 255, v - float(i)); }
)";
}

// light1 and light2: what the combiners' sources 1 and 2 are
std::string light_glsl(const Lighting &k) {
    if (!k.on) return "    const vec4 light1 = vec4(0.0), light2 = vec4(0.0);\n";
    const std::vector<int> order = tables(k);
    const auto place = [&](int table) { return std::to_string(std::find(order.begin(), order.end(), table) - order.begin()); };
    const auto look = [&](int table, int use, bool two_sided) {
        const char *how = !k.absolute[use] ? "table_signed(" : two_sided ? "table_abs(" : "table(";
        const std::string in = k.input[use] < 6 ? "angle[" + std::to_string(k.input[use]) + "]" : "0.0";
        return "l.scale[" + std::to_string(use) + "] * " + how + place(table) + ", " + in + ")";
    };
    const auto tex = [](u8 i) { return "tex" + std::to_string(std::min<int>(i, 2)); };
    std::string s = "    vec4 light1 = vec4(0.0, 0.0, 0.0, 1.0), light2 = light1;\n    {\n"
                    "    vec3 n = vec3(0.0, 0.0, 1.0), t = vec3(1.0, 0.0, 0.0);\n";
    if (k.bump == 1) s += "    n = " + tex(k.bump_texture) + ".rgb * 2.0 - 1.0;\n";
    if (k.bump == 1 && !k.bump_keep_z) s += "    n.z = sqrt(max(1.0 - dot(n.xy, n.xy), 0.0));\n";
    if (k.bump == 2) s += "    t = " + tex(k.bump_texture) + ".rgb * 2.0 - 1.0;\n";
    s += R"(    const vec3 z = unit(in_normal.xyz), x = unit(in_tangent.xyz - z * dot(z, in_tangent.xyz)), y = cross(z, x);
    const vec3 normal = mat3(x, y, z) * n, tangent = mat3(x, y, z) * t, view = unit(in_view.xyz);
    vec4 shadow = vec4(1.0);
)";
    if (k.shadow_first || k.shadow_second || k.shadow_alpha)
        s += std::string("    shadow = ") + (k.shadow_invert ? "1.0 - " : "") + tex(k.shadow_texture) + ";\n";
    int last = 0;
    for (int i = 0; i < kLights; i++)
        if (k.lights[i].on) last = i;
    for (int i = 0; i < kLights; i++) {
        const LightKind &t = k.lights[i];
        if (!t.on) continue;
        const auto times = [&](Use use, int table) { return k.uses[use] ? " * " + look(table, use, t.two_sided) : std::string(); };
        s += "    {\n    const Light me = l.lights[" + std::to_string(i) + "];\n    const vec3 to = me.position.xyz";
        s += t.directional ? ";\n" : " + in_view.xyz;\n";
        s += R"(    const vec3 dir = unit(to), sum = view + dir, middle = unit(sum);
    float angle[6] = float[6](dot(normal, middle), dot(view, middle), dot(normal, view), dot(dir, normal), dot(dir, me.spot.xyz), 0.0);
    float strength = 1.0;
)";
        if (k.kind == 8) s += "    angle[5] = dot(middle - normal * angle[0], tangent);\n";
        if (t.distance)
            s += "    strength = table(" + place(kDistance + i) + ", clamp(me.distance.x * length(to) + me.distance.y, 0.0, 1.0));\n";
        if (t.spot) s += "    strength *= " + look(kSpot + i, SP, t.two_sided) + ";\n";
        s += std::string("    const float facing = ") + (t.two_sided ? "abs(angle[3])" : "max(angle[3], 0.0)") + ";\n";
        s += "    const float geometry = min(facing / max(dot(sum, sum), 1e-6), 1.0);\n";
        s += "    vec3 reflected = vec3(1.0" + times(RR, kRed) + ");\n";
        if (k.uses[RG]) s += "    reflected.g = 1.0" + times(RG, kGreen) + ";\n";
        if (k.uses[RB]) s += "    reflected.b = 1.0" + times(RB, kBlue) + ";\n";
        s += "    vec3 shine = me.specular0.rgb" + times(D0, kD0) + (t.geometry0 ? " * geometry" : "") + ";\n";
        s += "    shine += reflected * me.specular1.rgb" + times(D1, kD1) + (t.geometry1 ? " * geometry" : "") + ";\n";
        if (k.clamp_highlights) s += "    if (facing == 0.0) shine = vec3(0.0);\n";
        s += std::string("    light1.rgb += (me.diffuse.rgb * facing") + (k.shadow_first && t.shadow ? " * shadow.rgb" : "") +
             " + me.ambient.rgb) * strength;\n";
        s += std::string("    light2.rgb += shine * strength") + (k.shadow_second && t.shadow ? " * shadow.rgb" : "") + ";\n";
        if (i == last && k.uses[FR]) {
            if (k.fresnel_to & 1) s += "    light1.a = 1.0" + times(FR, kFresnel) + ";\n";
            if (k.fresnel_to & 2) s += "    light2.a = 1.0" + times(FR, kFresnel) + ";\n";
        }
        s += "    }\n";
    }
    if (k.shadow_alpha && k.fresnel_to & 1) s += "    light1.a *= shadow.a;\n";
    if (k.shadow_alpha && k.fresnel_to & 2) s += "    light2.a *= shadow.a;\n";
    return s + "    light1.rgb += l.ambient.rgb;\n    light1 = cut(light1), light2 = cut(light2);\n    }\n";
}
}  // namespace gfx
