// The native renderer's front end: the engine's drawing methods, watched at the dispatcher, become gfx::Draw.
//
// Layouts: docs/engine-graphics.md. By the time the engine draws (kDraw), its state is resolved in its global renderer:
// nothing is read from the graphics chip's command lists or registers.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>

#include "gfx/draw.h"
#include "rt.h"
#include "versions.h"
#define XXH_INLINE_ALL
#include "xxhash/xxhash.h"

namespace mem {
u32 vaddr_to_paddr(u32 va);
}

void set_game_shaders(const GuestShader *s, u32 count) { gfx::shaders = {s, count}; }

namespace gfx {
std::span<const GuestShader> shaders;

namespace {
constexpr u32 kRenderer = 0x39FAF0;
constexpr u32 kLoadProgram = 0x187330, kDraw = 0x20B08C, kGroupEnd = 0x2EE42C;
// Inside the method that starts a group (0x2EE570), once it has applied the pending state: at its entry the camera and
// the program are still those of the draw before (22/12/2026: the second eye came out shifted). Both take it in r0.
constexpr u32 kGroupRepeat = 0x2029A8, kGroupRecord = 0x2F4208;
constexpr u32 kCommands = 0x363000;  // where the engine is writing in its command memory

// The engine's enumerations to codes, in tables it fills at the start: pointer to signed bytes, count
constexpr u32 kSources = 0x3625F8, kOperandsRgb = 0x3625E8, kOperandsA = 0x3625F0, kCombines = 0x362600,
              kBuffers = 0x362608, kScales = 0x362610, kCompares = 0x362618, kBlendOps = 0x362620,
              kBlendFactors = 0x362628, kStencilOps = 0x362630;
u8 code(u32 table, u32 v) { return v < r32(table + 4) ? r8(r32(table) + v) : 0; }

std::mutex m;
struct Made {
    u32 at;
    std::shared_ptr<const Draw> draw;
};
std::vector<Made> made;
std::map<u32, std::vector<std::shared_ptr<const Draw>>> groups;  // recorded groups, by their object
std::vector<std::shared_ptr<const Draw>> *recording;

float f32(u32 a) {
    float v;
    memcpy(&v, gptr(a), 4);
    return v;
}

void complain(const char *what, u32 v) {  // (once per kind and value)
    static std::map<std::pair<std::string, u32>, bool> said;
    if (!said.emplace(std::pair{std::string(what), v}, true).second) return;
    LOG("[gfx] not drawn natively: %s %X\n", what, v);
}

// ---- programs: known when the engine loads them, by the container's instruction count and the index in it
std::map<u32, int> programs;

void on_program(CPU *c) {
    const u32 file = r32(c->r[13]), index = r32(c->r[13] + 4);
    if (memcmp(gptr(file), "DVLB", 4)) return complain("shader container", file);
    const u32 instructions = r32(file + 8 + 4 * r32(file + 4) + 12);
    std::lock_guard<std::mutex> lk(m);
    programs[c->r[0]] = -1;
    for (int i = 0; i < (int)shaders.size(); i++)
        if (shaders[i].instructions == (int)instructions && shaders[i].index == (int)index)
            programs[c->r[0]] = i;
}

int find_program(u32 object) {
    std::lock_guard<std::mutex> lk(m);
    auto it = programs.find(object);
    return it == programs.end() ? -1 : it->second;
}

// ---- textures
Texture texture(int slot) {
    Texture t;
    const u32 o = r32(kRenderer + 0x264 + slot * 0x20);
    if (!o) return t;
    const u32 data = r32(o + 0x38 + r8(o + 0x735) * 0xAC);  // (videos go round six buffers)
    if (!data) return t;
    // the engine's formats, as the texture decoder numbers them
    static const s8 formats[30] = {0,  4,  2,  1,  3,  -1, 0,  0,  1,  6,  -1, 5,  9,  7, 10,
                                   8,  11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 6, 12, 13};
    const u8 f = r8(o + 0x14);
    const u8 wrap = r8(o + 0x485) & 15, filter = r8(o + 0x484) & 7;
    t.address = mem::vaddr_to_paddr(data);
    const bool turned = r32(o + 0x480) & 2;
    t.w = r16(o + (turned ? 0x462 : 0x460)), t.h = r16(o + (turned ? 0x460 : 0x462));
    t.wrap_s = turned ? wrap >> 2 : wrap & 3, t.wrap_t = turned ? wrap & 3 : wrap >> 2;
    t.mag_linear = filter & 1, t.min_linear = filter == 2 || filter == 3 || filter >= 6, t.mip_linear = filter >= 4;
    t.lod_bias = f32(o + 0x488) + f32(kRenderer + 0x1CC);
    for (int i = 0; i < 4; i++) t.border[i] = r8(o + 0x48C + i) / 255.0f;
    if (is_target(t.address)) return t;
    if (f >= std::size(formats) || formats[f] < 0) {
        complain("texture format", f);
        t.address = 0;
        return t;
    }
    t.format = formats[f];
    static const u8 bits[14] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8};
    const auto level_bytes = [&](u32 l) { return (t.w >> l) * (t.h >> l) * bits[t.format] / 8; };
    while (t.levels < r8(o + 0x1F) && t.w >> t.levels >= 8 && t.h >> t.levels >= 8) t.levels++;
    u32 bytes = 0, texels = 0;
    for (u32 l = 0; l < t.levels; l++) bytes += level_bytes(l), texels += (t.w >> l) * (t.h >> l);
    t.hash = XXH3_64bits_withSeed(gptr(data), bytes, (u64)t.w << 32 | t.levels << 28 | t.h << 8 | t.format);
    struct Decoded {
        std::shared_ptr<const std::vector<u32>> pixels;
        u64 used;
    };
    static std::unordered_map<u64, Decoded> decoded;
    static u64 swept;
    if (g_frame >= swept + kKeepFrames) {  // (each picture of a video is another texture)
        swept = g_frame;
        std::erase_if(decoded, [](const auto &d) { return d.second.used + kKeepFrames < g_frame; });
    }
    Decoded &entry = decoded[t.hash];
    entry.used = g_frame;
    auto &px = entry.pixels;
    if (!px) {
        auto v = std::make_shared<std::vector<u32>>(texels);
        u32 from = data, to = 0;
        for (u32 l = 0; l < t.levels; from += level_bytes(l), to += (t.w >> l) * (t.h >> l), l++)
            texture_decode(gptr(from), t.w >> l, t.h >> l, t.format, v->data() + to);
        px = v;
    }
    t.pixels = px;
    return t;
}

// ---- vertices
struct Element {
    int components = 0;
    char type = 0;  // f, b (signed byte), B, s
    u32 at = 0;     // offset in the vertex
    bool fixed = false;
    std::array<float, 4> value{0, 0, 0, 0};
};

bool elements(u32 vb, std::array<Element, kAttributes> &out, u32 &stride) {
    static const u32 kTypes = 0x33E4A0, kCounts = 0x33E3F8;
    u32 at = 0, align = 1;
    for (int i = 0; i < kAttributes; i++) {
        const u32 d = vb + 8 + 4 * i;
        const u8 flags = r8(d + 3), kind = r8(d);
        Element &e = out[i];
        if (flags & 2) {
            e.components = r32(kCounts + 4 * kind);
            switch (r32(kTypes + 4 * kind)) {
            case 0x1400: e.type = 'b'; break;
            case 0x1401: e.type = 'B'; break;
            case 0x1402: e.type = 's'; break;
            case 0x1406: e.type = 'f'; break;
            }
            if (!e.type || e.components < 1 || e.components > 4) {
                complain("vertex element kind", kind);
                return false;
            }
            const u32 size = e.type == 'f' ? 4 : e.type == 's' ? 2 : 1;
            at = (at + size - 1) & ~(size - 1), align = std::max(align, size);
            e.at = at, at += size * e.components;
        } else if (flags & 1) {
            const u32 v = r32(vb + 0x48) + (r8(d + 1) & ~3u);
            e.fixed = true;
            for (int k = 0; k < 4; k++) e.value[k] = f32(v + 4 * k);
        }
    }
    stride = (at + align - 1) & ~(align - 1);
    return true;
}

float component(const u8 *p, char type, int k) {
    switch (type) {
    case 'f': { float v; memcpy(&v, p + 4 * k, 4); return v; }
    case 's': { s16 v; memcpy(&v, p + 2 * k, 2); return v; }
    case 'b': return (s8)p[k];
    default: return p[k];
    }
}

bool geometry(Draw &d, u32 vb, u32 ib, u32 count) {
    std::array<Element, kAttributes> es;
    u32 stride = 0;
    if (!elements(vb, es, stride)) return false;
    // a buffer just written is drawn from the half it was written to: kDraw swaps the halves first
    const bool swap = r32(kRenderer + 0x2410) != vb && (!r8(vb + 0x58) || r8(vb + 0x5A));
    const u32 half = swap ? r8(vb + 0x5C) : !r8(vb + 0x5C);
    const u8 *data = gptr(r32(vb + 0x40 + 4 * half));
    const u16 *index = (const u16 *)gptr(r32(ib + 0x10));
    const u16 lo = *std::min_element(index, index + count), hi = *std::max_element(index, index + count);
    d.indices.resize(count);
    for (u32 i = 0; i < count; i++) d.indices[i] = index[i] - lo;
    d.vertices.reserve((size_t)(hi - lo + 1) * 4 * kAttributes);
    const u32 used = shaders[d.program].attributes;
    for (u32 v = lo; v <= hi; v++)
        for (int i = 0; i < kAttributes; i++) {
            if (!(used >> i & 1)) continue;
            const Element &e = es[i];
            for (int k = 0; k < 4; k++)
                d.vertices.push_back(e.components ? (k < e.components ? component(data + v * stride + e.at, e.type, k)
                                                                      : k == 3 ? 1.0f : 0.0f)
                                                  : e.value[k]);
        }
    return true;
}

// ---- state
void combiners(Draw &d) {
    const u32 o = r32(kRenderer + 0x25C), n = o ? r16(o + 0xC) : 0;
    for (u32 i = 0; i < kStages; i++) {
        Stage &t = d.combiner.stages[i];
        t = {{15, 15, 15}, {15, 15, 15}, {}, {}, 0, 0, 0, 0, 0, 0};
        d.stage_color[i] = {0, 0, 0, 0};
        if (i >= n) continue;
        const u8 *b = gptr(r32(o + 4) + 16 * i);
        const u8 rgb[3] = {(u8)(b[1] >> 4), (u8)(b[2] & 15), (u8)(b[2] >> 4)};
        const u8 a[3] = {(u8)(b[5] >> 4), (u8)(b[6] & 15), (u8)(b[6] >> 4)};
        const u8 op_rgb[3] = {(u8)(b[0] & 15), (u8)(b[0] >> 4), (u8)(b[1] & 15)};
        const u8 op_a[3] = {(u8)(b[4] & 15), (u8)(b[4] >> 4), (u8)(b[5] & 15)};
        for (int j = 0; j < 3; j++) {
            t.source_rgb[j] = code(kSources, rgb[j]), t.source_a[j] = code(kSources, a[j]);
            t.operand_rgb[j] = code(kOperandsRgb, op_rgb[j]), t.operand_a[j] = code(kOperandsA, op_a[j]);
        }
        t.combine_rgb = code(kCombines, b[3] & 15), t.combine_a = code(kCombines, b[7] & 15);
        t.scale_rgb = code(kScales, b[3] >> 4 & 3), t.scale_a = code(kScales, b[7] >> 4 & 3);
        // a stage says whether the buffer takes the result of the one before
        if (i && i < 5) {
            Stage &before = d.combiner.stages[i - 1];
            before.buffer_rgb = code(kBuffers, b[3] >> 6), before.buffer_a = code(kBuffers, b[7] >> 6);
        }
        for (int k = 0; k < 4; k++) d.stage_color[i][k] = b[11 - k] / 255.0f;
        if (!i)
            for (int k = 0; k < 4; k++) d.buffer_color[k] = b[15 - k] / 255.0f;
    }
}

void state(Draw &d) {
    const u32 s = kRenderer + 0x2E0;
    State &t = d.state;
    t.color_mask = r8(s) & 15;
    t.blend = (r8(s + 2) & 0x0C) != 0;
    const bool alpha_test = r8(s + 2) & 0x30;
    t.depth_test = (r8(s + 2) & 0xC0) != 0;
    t.depth_write = t.depth_test && r8(s + 1) & 3;  // (0x300D60: without the test there is no writing either)
    if (r8(s + 3) & 0x0C) {
        t.stencil = 1, t.stencil_write = (r8(s + 1) & 0x0C) != 0;
        t.stencil_func = code(kCompares, r8(s + 9) & 15), t.stencil_fail = code(kStencilOps, r8(s + 9) >> 4);
        t.stencil_depth_fail = code(kStencilOps, r8(s + 0xA) & 15), t.stencil_pass = code(kStencilOps, r8(s + 0xA) >> 4);
        t.stencil_ref = (u8)(r32(s + 0xC) >> 10), t.stencil_mask = (u8)(r32(s + 0xC) >> 20);
    }
    t.cull = r8(s + 3) & 0xC0 ? (r32(s + 0xC) >> 30 ? 2 : 1) : 0;
    const u16 rgb = r16(s + 4), a = r16(s + 6);
    t.blend_op_rgb = code(kBlendOps, rgb & 15), t.blend_op_a = code(kBlendOps, a & 15);
    t.src_rgb = code(kBlendFactors, rgb >> 4 & 63), t.dst_rgb = code(kBlendFactors, rgb >> 10);
    t.src_a = code(kBlendFactors, a >> 4 & 63), t.dst_a = code(kBlendFactors, a >> 10);
    t.depth_func = code(kCompares, r8(s + 8) >> 4);
    d.combiner.alpha_func = alpha_test ? code(kCompares, r8(s + 8) & 15) : 1;
    d.alpha_ref = (float)(r32(s + 0xC) & 255);
}

void depth_range(Draw &d) {  // from 0x30EAA4
    const u32 r = kRenderer + 0x252C + 0x200;
    if (f32(r)) return complain("depth by w", r32(r));
    if (r16(r + 0x1A)) return complain("kind of fragment", r16(r + 0x1A));
    const float near = f32(r + 0x10), far = f32(r + 0x14);
    d.depth_offset = near - (near - far) * f32(r + 0xC) / (float)((1u << (r16(r + 0x18) & 31)) - 1);
}

void fog(Draw &d) {
    const u32 f = kRenderer + 0x252C + 0x268, table = r32(f + 0x14);
    if (r32(f + 0xC) != 0xB60 || !table) return;
    d.combiner.fog = r32(f + 0x10) == 1 ? 2 : 1;
    for (int i = 0; i < 3; i++) d.fog_color[i] = f32(f + 4 * i);
    for (int i = 0; i < 129; i++) d.fog[i] = std::clamp(f32(table + 4 + 4 * i), 0.0f, 1.0f);
}

bool target(Draw &d) {
    const u32 o = r32(kRenderer + 0x234);
    if (!o || !r32(o + 0x10)) return false;
    d.target.color = mem::vaddr_to_paddr(r32(o + 0x10));
    d.target.depth = r32(o + 0x24) ? mem::vaddr_to_paddr(r32(o + 0x24)) : 0;
    // the engine's sizes are upright; the console's screens are on their side, and so are its targets
    d.target.w = r16(o + 6), d.target.h = r16(o + 4);
    d.viewport = {0, 0, r16(kRenderer + 0x1116), r16(kRenderer + 0x1114)};
    return true;
}

// RECOMP_GFXTRACE: one line per draw, clear and copy
void on_draw(CPU *c) {
    if (tracing())
        LOG("[gfxtrace] draw at %X vb %X ib %X count %u program %X target %X primitive %X\n", r32(kCommands), c->r[1],
            c->r[2], c->r[3], r32(kRenderer + 0x258), r32(kRenderer + 0x234), r32(c->r[2] + 0xC));
    const u32 vb = c->r[1], ib = c->r[2], count = c->r[3], object = r32(kRenderer + 0x258);
    if (!count || !object) return;
    auto d = std::make_shared<Draw>();
    d->program = find_program(object);
    if (d->program < 0) return complain("program", object);
    d->primitive = r32(ib + 0xC);
    if (d->primitive < 4 || d->primitive > 6) return complain("primitive", d->primitive);
    if (!target(*d) || !geometry(*d, vb, ib, count)) return;
    memcpy(d->constants.data(), gptr(object + 0xA8C), sizeof d->constants);
    combiners(*d);
    state(*d);
    depth_range(*d);
    fog(*d);
    lighting(*d);
    for (int i = 0; i < kTextures; i++) d->textures[i] = texture(i);
    std::lock_guard<std::mutex> lk(m);
    if (recording) recording->push_back(d);
    made.push_back({r32(kCommands), std::move(d)});
}

void on_group_record(CPU *c) {
    std::lock_guard<std::mutex> lk(m);
    recording = &groups[c->r[0]];
    recording->clear();
}

// A group already recorded is drawn again with the camera of now: the engine does it for the second eye.
void on_group_repeat(CPU *c) {
    std::lock_guard<std::mutex> lk(m);
    const u32 object = r32(kRenderer + 0x258);
    for (const auto &old : groups[c->r[0]]) {
        auto d = std::make_shared<Draw>(*old);
        const GuestShader &p = shaders[d->program];
        for (int i = 0; object && i < p.nsymbols; i++) {
            const GuestShaderSymbol &s = p.symbols[i];
            if (strcmp(s.name, "unf_vtx_cmr_prj") && strcmp(s.name, "unf_vtx_glb_cmr") && strcmp(s.name, "unf_vtx_eye"))
                continue;
            memcpy(&d->constants[s.first], gptr(object + 0xA8C + 16 * s.first), 16 * (s.last - s.first + 1));
        }
        target(*d);
        made.push_back({r32(kCommands), std::move(d)});
    }
}

void on_group_end(CPU *) {
    std::lock_guard<std::mutex> lk(m);
    recording = nullptr;
}
}  // namespace

static std::atomic<u64> trace_until;
bool tracing() {
    static const bool on = getenv("RECOMP_GFXTRACE") != nullptr;
    return on || g_frame < trace_until;
}
void trace(u64 frames) { trace_until = g_frame + frames; }

void capture_init() {
    rt_add_dispatch_hook(versions::at(kLoadProgram), on_program);
    rt_add_dispatch_hook(versions::at(kDraw), on_draw);
    rt_add_dispatch_hook(versions::at(kGroupRepeat), on_group_repeat);
    rt_add_dispatch_hook(versions::at(kGroupRecord), on_group_record);
    rt_add_dispatch_hook(versions::at(kGroupEnd), on_group_end);
}

std::vector<std::shared_ptr<const Draw>> take_draws(u32 address, u32 size) {
    std::vector<std::shared_ptr<const Draw>> out;
    std::lock_guard<std::mutex> lk(m);
    if (tracing())
        LOG("[gfxtrace] list %X +%X, %zu draws waiting, first at %X\n", address, size, made.size(), made.empty() ? 0 : made[0].at);
    std::erase_if(made, [&](Made &d) {
        if (d.at < address || d.at >= address + size) return false;
        out.push_back(std::move(d.draw));
        return true;
    });
    return out;
}
}  // namespace gfx
