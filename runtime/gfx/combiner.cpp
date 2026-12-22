// A material's texture combiners as a fragment shader of its own, written once per combination.
#include "gfx/draw.h"

namespace gfx {
namespace {
std::string source(u8 s, int stage) {
    switch (s) {
    case 0: return "color";
    case 1: return "light1";
    case 2: return "light2";
    case 3: return "tex0";
    case 4: return "tex1";
    case 5: return "tex2";
    case 13: return "buf";
    case 14: return "u.stage[" + std::to_string(stage) + "]";
    case 15: return "prev";
    default: return "vec4(0.0)";
    }
}

std::string operand_rgb(u8 op, const std::string &v) {
    static const char *const part[8] = {"rgb", "aaa", "rrr", "?", "ggg", "?", "bbb", "?"};
    const std::string x = v + "." + part[(op >> 1) & 7];
    return op & 1 ? "(1.0 - " + x + ")" : x;
}

std::string operand_a(u8 op, const std::string &v) {
    const std::string x = v + "." + "argb"[(op >> 1) & 3];
    return op & 1 ? "(1.0 - " + x + ")" : x;
}

std::string combine(u8 how, const std::string &a, const std::string &b, const std::string &c) {
    switch (how) {
    case 0: return a;
    case 1: return a + " * " + b;
    case 2: return a + " + " + b;
    case 3: return a + " + " + b + " - 0.5";
    case 4: return "mix(" + b + ", " + a + ", " + c + ")";
    case 5: return a + " - " + b;
    case 8: return a + " * " + b + " + " + c;
    case 9: return "min(" + a + " + " + b + ", 1.0) * " + c;
    default: return a;
    }
}
}  // namespace

std::string fragment_glsl(const Combiner &k) {
    std::string s = R"(#version 450
layout(location = 0) in vec4 in_color;
layout(location = 1) in vec4 in_tex0;
layout(location = 2) in vec4 in_tex1;
layout(location = 3) in vec4 in_tex2;
layout(set = 0, binding = 1, std140) uniform Material { vec4 stage[6]; vec4 buf; vec4 fog_color; vec4 fog[33]; float alpha_ref; } u;
layout(set = 0, binding = 2) uniform sampler2D s0;
layout(set = 0, binding = 3) uniform sampler2D s1;
layout(set = 0, binding = 4) uniform sampler2D s2;
layout(location = 0) out vec4 result;
// each stage works with 8 bits per channel: its inputs are rounded and its result is cut (the margin is below 1/255,
// the smallest step of a product)
vec4 q(vec4 v) { return round(clamp(v, 0.0, 1.0) * 255.0) / 255.0; }
float fog_at(int i) { return u.fog[i >> 2][i & 3]; }
vec4 cut(vec4 v) { return floor(clamp(v, 0.0, 1.0) * 255.0 + 0.002) / 255.0; }
)";
    if (k.light.on) s += light_declarations();
    s += R"(void main() {
    vec4 color = q(in_color), tex0 = q(texture(s0, in_tex0.xy)), tex1 = q(texture(s1, in_tex1.xy)), tex2 = q(texture(s2, in_tex2.xy));
    vec4 prev = vec4(0.0), buf = vec4(0.0), next_buf = u.buf;
    vec3 rgb;
    float a;
)";
    s += light_glsl(k.light);
    for (int i = 0; i < kStages; i++) {
        const Stage &t = k.stages[i];
        std::string c[3], a[3];
        for (int j = 0; j < 3; j++) {
            c[j] = operand_rgb(t.operand_rgb[j], source(t.source_rgb[j], i));
            a[j] = operand_a(t.operand_a[j], source(t.source_a[j], i));
        }
        if (t.combine_rgb == 6 || t.combine_rgb == 7)
            s += "    rgb = vec3(4.0 * dot(" + c[0] + " - 0.5, " + c[1] + " - 0.5));\n";
        else
            s += "    rgb = " + combine(t.combine_rgb, c[0], c[1], c[2]) + ";\n";
        s += "    a = " + (t.combine_rgb == 7 ? "rgb.r" : combine(t.combine_a, a[0], a[1], a[2])) + ";\n";
        s += "    prev = q(cut(vec4(rgb, a)) * vec4(vec3(" + std::to_string(1 << t.scale_rgb) + ".0), " +
             std::to_string(1 << t.scale_a) + ".0));\n";
        s += "    buf = next_buf;\n";  // (what a stage leaves in the buffer is seen two stages later)
        if (t.buffer_rgb) s += "    next_buf.rgb = prev.rgb;\n";
        if (t.buffer_a) s += "    next_buf.a = prev.a;\n";
    }
    static const char *const compare[8] = {"false", "true", "==", "!=", "<", "<=", ">", ">="};
    if (k.alpha_func == 0) s += "    discard;\n";
    if (k.alpha_func > 1)
        s += std::string("    if (!(round(prev.a * 255.0) ") + compare[k.alpha_func & 7] + " u.alpha_ref)) discard;\n";
    if (k.fog)
        s += std::string("    float z = clamp(") + (k.fog == 2 ? "1.0 - gl_FragCoord.z" : "gl_FragCoord.z") +
             ", 0.0, 1.0) * 128.0;\n    int i = min(int(z), 127);\n"
             "    prev.rgb = mix(u.fog_color.rgb, prev.rgb, mix(fog_at(i), fog_at(i + 1), z - float(i)));\n";
    return s + "    result = prev;\n}\n";
}
}  // namespace gfx
