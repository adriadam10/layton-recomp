// The native renderer's parts: what it draws (the engine's drawing state, read from its objects when it draws) and what
// the rest of the runtime asks it.
#pragma once
#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "cpu.h"

namespace gfx {
constexpr int kAttributes = 10, kConstants = 96, kStages = 6, kTextures = 3, kLights = 8;
constexpr u64 kKeepFrames = 120;  // a texture not drawn for this long is let go

extern std::span<const GuestShader> shaders;  // the game's vertex programs (set_game_shaders)

// A stage of the texture combiners. The codes are the ones of the engine's own tables: see combiner.cpp.
struct Stage {
    u8 source_rgb[3], source_a[3], operand_rgb[3], operand_a[3];
    u8 combine_rgb, combine_a, scale_rgb, scale_a, buffer_rgb, buffer_a;
    bool operator==(const Stage &) const = default;
};

struct LightKind {
    u8 on, directional, two_sided, geometry0, geometry1, spot, distance, shadow;
    bool operator==(const LightKind &) const = default;
};

// What a lit material's shader depends on. In the arrays of 7: d0, d1, spot, fresnel, red, green, blue (light.cpp).
struct Lighting {
    u8 on, kind;
    u8 uses[7], absolute[7], input[7];
    u8 shadow_texture, shadow_invert, shadow_first, shadow_second, shadow_alpha;
    u8 bump, bump_texture, bump_keep_z;  // bump: 1 the normal, 2 the tangent
    u8 clamp_highlights, fresnel_to;     // fresnel_to: bit 0 the first light colour's alpha, 1 the second's
    std::array<LightKind, kLights> lights;
    bool operator==(const Lighting &) const = default;
};

struct LightValues {
    float ambient[4], diffuse[4], specular0[4], specular1[4], position[4], spot[4], distance[4];
};
struct LightData {  // (as the shader has it)
    float ambient[4], scale[8];
    LightValues lights[kLights];
};

struct Combiner {
    std::array<Stage, kStages> stages;
    Lighting light;
    u8 alpha_func;  // 1: always (no test)
    u8 fog;         // 0 none, 1 by depth, 2 by depth from the far end
    bool operator==(const Combiner &) const = default;
};

struct State {
    u8 color_mask, depth_test, depth_write, depth_func;  // depth_func and the alpha test's: 0 never, 1 always, 2 =, 3 !=, 4 <, 5 <=, 6 >, 7 >=
    u8 stencil, stencil_write, stencil_func, stencil_fail, stencil_depth_fail, stencil_pass, stencil_ref, stencil_mask;
    u8 blend, blend_op_rgb, blend_op_a, src_rgb, dst_rgb, src_a, dst_a;
    u8 cull;  // 0 none, 1, 2: which face
    bool operator==(const State &) const = default;
};

struct Texture {
    u32 address = 0;  // physical; 0: none bound
    u32 w = 0, h = 0, format = 0;
    u8 wrap_s = 0, wrap_t = 0;  // 0 clamp, 1 border, 2 repeat, 3 mirror
    bool mag_linear = false, min_linear = false, mip_linear = false;
    u32 levels = 1;  // (each half the one before, one after another in `pixels`)
    float lod_bias = 0;
    std::array<float, 4> border{};
    std::shared_ptr<const std::vector<u32>> pixels;  // null when it is a render target
    u64 hash = 0;
};

struct Target {
    u32 color = 0, depth = 0;  // physical addresses
    u32 w = 0, h = 0;
};

struct Draw {
    int program = -1;                               // index in gfx::shaders
    u32 primitive = 0;                              // 4 triangles, 5 strip, 6 fan
    std::vector<float> vertices;                    // the attributes the program reads, 4 floats each
    std::vector<u16> indices;
    std::array<std::array<float, 4>, kConstants> constants;
    Combiner combiner{};
    std::array<std::array<float, 4>, kStages> stage_color;
    std::array<float, 4> buffer_color;
    float alpha_ref = 0;
    float depth_offset = 0;
    std::array<float, 4> fog_color{};
    std::array<float, 132> fog{};  // how much of the drawing stays, at 129 depths
    LightData light{};
    std::vector<float> light_tables;  // 256 pairs each: a value and the change to the next
    State state;
    std::array<Texture, kTextures> textures;
    Target target;
    std::array<s32, 4> viewport;  // x, y, w, h
};

std::string fragment_glsl(const Combiner &c);

// light.cpp
void lighting(Draw &d);
const char *light_declarations();
std::string light_glsl(const Lighting &k);

// capture.cpp
bool tracing();      // RECOMP_GFXTRACE, or the frames asked for with trace()
void trace(u64 frames);
void capture_init();
// The draws made while the engine filled this stretch of its command memory. Its contents are never read: the place
// only says which draws come between two clears or copies, which the game asks for in the same queue.
std::vector<std::shared_ptr<const Draw>> take_draws(u32 address, u32 size);

// render.cpp: all from the graphics queue's thread, but display_image
void render(const std::vector<std::shared_ptr<const Draw>> &draws);
void clear(u32 paddr, u32 value, u32 bytes_per_pixel);
void present(u32 from, u32 to, u32 w, u32 h, bool flip);
void fetch(u32 paddr, u32 to);  // a target's picture, to the game's memory
// the image shown at a framebuffer, upright, 400 x 240 or 320 x 240, valid until the thread's next call; 0 if there is
// none, else its version: each new image has another
u64 display_image(u32 framebuffer, const u32 **rgba, int *w, int *h);
void forget_image(u32 framebuffer);  // what it shows now is in the game's memory
bool is_target(u32 paddr);           // (any thread)

// memory.cpp: work on the game's memory, by its addresses
void texture_decode(const u8 *src, u32 w, u32 h, u32 fmt, u32 *out);  // RGBA; the first stored row goes last
void store_target(u32 to, const u32 *rows, u32 w, u32 h);
void fill(u32 start, u32 end, u32 value, u32 bytes_per_pixel);
void convert(u32 from, u32 to, u32 in_size, u32 out_size, u32 flags);  // an image between linear and tiled
void copy(u32 from, u32 to, u32 size, u32 in_width_gap, u32 out_width_gap);
}  // namespace gfx
