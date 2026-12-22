// What the game asks to be done with its own memory: textures decoded, stretches filled, and images copied between
// the linear and the tiled layout. The targets the renderer draws in are not here: they live in Vulkan (render.cpp).
#include <algorithm>
#include <cstring>

#include "gfx/draw.h"
#include "rt.h"

namespace gfx {
namespace {
constexpr u32 kFormatBits[16] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8, 0, 0};

s32 sbits(u32 v, u32 at, u32 n) { return (s32)(v << (32 - at - n)) >> (32 - n); }  // n bits from bit `at`, signed
u32 rgba(u32 r, u32 g, u32 b, u32 a) { return r | (g << 8) | (b << 16) | (a << 24); }
u32 c4(u32 v) { return (v << 4) | v; }
u32 c5(u32 v) { return (v << 3) | (v >> 2); }
u32 c6(u32 v) { return (v << 2) | (v >> 4); }

// images go in tiles of 8 x 8 pixels, whose pixels go in Z order
u32 morton8(u32 x, u32 y) {
    static constexpr u8 xl[8] = {0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x14, 0x15};
    static constexpr u8 yl[8] = {0x00, 0x02, 0x08, 0x0a, 0x20, 0x22, 0x28, 0x2a};
    return xl[x & 7] + yl[y & 7];
}
u32 tiled(u32 x, u32 y, u32 width) { return (y & ~7u) * width + (x & ~7u) * 8 + morton8(x, y); }

u32 decode_etc1_texel(u64 blk, u32 x, u32 y) {
    static const int mod[8][2] = {{2, 8},   {5, 17},  {9, 29},   {13, 42},
                                  {18, 60}, {24, 80}, {33, 106}, {47, 183}};
    const u32 texel = 4 * x + y;
    const bool flip = (blk >> 32) & 1, diff = (blk >> 33) & 1;
    if (flip) std::swap(x, y);
    int r, gg, b;
    if (diff) {
        r = (int)((blk >> 59) & 31);
        gg = (int)((blk >> 51) & 31);
        b = (int)((blk >> 43) & 31);
        if (x >= 2) {
            r += sbits((u32)(blk >> 32), 56 - 32, 3);
            gg += sbits((u32)(blk >> 32), 48 - 32, 3);
            b += sbits((u32)(blk >> 32), 40 - 32, 3);
        }
        r = c5(r & 31);
        gg = c5(gg & 31);
        b = c5(b & 31);
    } else if (x < 2) {
        r = c4((blk >> 60) & 15);
        gg = c4((blk >> 52) & 15);
        b = c4((blk >> 44) & 15);
    } else {
        r = c4((blk >> 56) & 15);
        gg = c4((blk >> 48) & 15);
        b = c4((blk >> 40) & 15);
    }
    const u32 table = x < 2 ? (blk >> 37) & 7 : (blk >> 34) & 7;
    int m = mod[table][(blk >> texel) & 1];
    if ((blk >> (16 + texel)) & 1) m = -m;
    auto cl = [](int v) { return (u32)(v < 0 ? 0 : v > 255 ? 255 : v); };
    return rgba(cl(r + m), cl(gg + m), cl(b + m), 255);
}

u32 decode_texel(const u8 *tile, u32 x, u32 y, u32 fmt) {
    const u32 m = morton8(x, y);
    switch (fmt) {
    case 0: { const u8 *p = tile + m * 4; return rgba(p[3], p[2], p[1], p[0]); }
    case 1: { const u8 *p = tile + m * 3; return rgba(p[2], p[1], p[0], 255); }
    case 2: {
        u32 v = tile[m * 2] | (tile[m * 2 + 1] << 8);
        return rgba(c5(v >> 11), c5((v >> 6) & 31), c5((v >> 1) & 31), (v & 1) * 255);
    }
    case 3: {
        u32 v = tile[m * 2] | (tile[m * 2 + 1] << 8);
        return rgba(c5(v >> 11), c6((v >> 5) & 63), c5(v & 31), 255);
    }
    case 4: {
        u32 v = tile[m * 2] | (tile[m * 2 + 1] << 8);
        return rgba(c4(v >> 12), c4((v >> 8) & 15), c4((v >> 4) & 15), c4(v & 15));
    }
    case 5: { const u8 *p = tile + m * 2; return rgba(p[1], p[1], p[1], p[0]); }
    case 6: { const u8 *p = tile + m * 2; return rgba(p[1], p[0], 0, 255); }
    case 7: { u32 i = tile[m]; return rgba(i, i, i, 255); }
    case 8: return rgba(0, 0, 0, tile[m]);
    case 9: { u32 i = c4(tile[m] >> 4), a = c4(tile[m] & 15); return rgba(i, i, i, a); }
    case 10: {
        u32 b = tile[m / 2];
        u32 i = c4((m & 1) ? b >> 4 : b & 15);
        return rgba(i, i, i, 255);
    }
    case 11: {
        u32 b = tile[m / 2];
        return rgba(0, 0, 0, c4((m & 1) ? b >> 4 : b & 15));
    }
    case 12:
    case 13: {
        const bool alpha = fmt == 13;
        const u32 sub = (x / 4) + 2 * (y / 4);
        const u8 *sp = tile + sub * (alpha ? 16 : 8);
        x &= 3;
        y &= 3;
        u32 a = 255;
        if (alpha) {
            u64 pa;
            memcpy(&pa, sp, 8);
            a = c4((pa >> (4 * (x * 4 + y))) & 15);
            sp += 8;
        }
        u64 blk;
        memcpy(&blk, sp, 8);
        return (decode_etc1_texel(blk, x, y) & 0xffffff) | (a << 24);
    }
    default: return 0;
    }
}

// the formats of screens and copies: RGBA8, RGB8, RGB565, RGB5A1, RGBA4
u32 pixel_bytes(u32 fmt) { return fmt == 0 ? 4 : fmt == 1 ? 3 : 2; }

u32 decode_pixel(u32 fmt, const u8 *p) {
    switch (fmt) {
    case 0: return rgba(p[3], p[2], p[1], p[0]);
    case 1: return rgba(p[2], p[1], p[0], 255);
    case 2: {
        u32 v = p[0] | (p[1] << 8);
        return rgba(c5(v >> 11), c6((v >> 5) & 63), c5(v & 31), 255);
    }
    case 3: {
        u32 v = p[0] | (p[1] << 8);
        return rgba(c5(v >> 11), c5((v >> 6) & 31), c5((v >> 1) & 31), (v & 1) * 255);
    }
    case 4: {
        u32 v = p[0] | (p[1] << 8);
        return rgba(c4(v >> 12), c4((v >> 8) & 15), c4((v >> 4) & 15), c4(v & 15));
    }
    default: return 0;
    }
}

void encode_pixel(u32 fmt, u32 c, u8 *p) {
    u32 r = c & 255, gg = (c >> 8) & 255, b = (c >> 16) & 255, a = c >> 24;
    switch (fmt) {
    case 0: p[0] = a; p[1] = b; p[2] = gg; p[3] = r; break;
    case 1: p[0] = b; p[1] = gg; p[2] = r; break;
    case 2: {
        u32 v = ((r >> 3) << 11) | ((gg >> 2) << 5) | (b >> 3);
        p[0] = v; p[1] = v >> 8;
        break;
    }
    case 3: {
        u32 v = ((r >> 3) << 11) | ((gg >> 3) << 6) | ((b >> 3) << 1) | (a >> 7);
        p[0] = v; p[1] = v >> 8;
        break;
    }
    case 4: {
        u32 v = ((r >> 4) << 12) | ((gg >> 4) << 8) | ((b >> 4) << 4) | (a >> 4);
        p[0] = v; p[1] = v >> 8;
        break;
    }
    default: break;
    }
}

}  // namespace

void texture_decode(const u8 *src, u32 w, u32 h, u32 fmt, u32 *out) {
    const u32 tile_bytes = 64 * kFormatBits[fmt & 15] / 8;
    const u32 tw = w / 8, th = h / 8;
    for (u32 ty = 0; ty < th; ty++) {
        for (u32 tx = 0; tx < tw; tx++) {
            const u8 *tile = src + (ty * tw + tx) * tile_bytes;
            for (u32 y = 0; y < 8; y++) {
                u32 *row = out + (h - 1 - (ty * 8 + y)) * w + tx * 8;
                for (u32 x = 0; x < 8; x++) row[x] = decode_texel(tile, x, y, fmt);
            }
        }
    }
}

void store_target(u32 to, const u32 *rows, u32 w, u32 h) {  // (as texture_decode takes it: RGBA8, the last row first)
    u8 *out = gptr(to);
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) encode_pixel(0, rows[(size_t)(h - 1 - y) * w + x], out + tiled(x, y, w) * 4);
}

void fill(u32 start, u32 end, u32 value, u32 bytes_per_pixel) {
    if (end <= start) return;
    u8 *p = gptr(start);
    const u32 size = (end - start) / bytes_per_pixel * bytes_per_pixel;
    if (!size) return;
    memcpy(p, &value, bytes_per_pixel);
    for (u32 done = bytes_per_pixel; done < size;) {  // twice as much each time
        const u32 n = std::min(done, size - done);
        memcpy(p + done, p, n);
        done += n;
    }
}

void convert(u32 from, u32 to, u32 in_size, u32 out_size, u32 flags) {
    const bool flip = flags & 1, from_linear = flags & 2, crop = flags & 4, same_layout = flags & 0x20;
    const u32 in_fmt = flags >> 8 & 7, out_fmt = flags >> 12 & 7, scaling = flags >> 24 & 3;
    const u32 in_w = in_size & 0xFFFF, out_w0 = out_size & 0xFFFF, out_h0 = out_size >> 16;
    if (flags & 8 || in_fmt > 4 || out_fmt > 4 || scaling > 2) {
        LOG("[gfx] image copy not done: flags %08X\n", flags);
        return;
    }
    const u32 in_bytes = pixel_bytes(in_fmt), out_bytes = pixel_bytes(out_fmt);
    if (!in_w || !out_w0 || !out_h0) return;
    if (flip && crop) to += (in_w - out_w0) * (out_h0 - 1) * out_bytes;
    const u32 across = scaling ? 2 : 1, down = scaling == 2 ? 2 : 1;
    const u32 out_w = out_w0 / across, out_h = out_h0 / down;
    const u8 *src = gptr(from);
    u8 *dst = gptr(to);
    for (u32 y = 0; y < out_h; y++)
        for (u32 x = 0; x < out_w; x++) {
            const u32 ix = x * across, iy = y * down, oy = flip ? out_h - 1 - y : y;
            const u8 *p = src + (from_linear ? ix + iy * in_w : tiled(ix, iy, in_w)) * in_bytes;
            const u32 n = across * down;  // pixels averaged: next to each other in a tile
            u32 sum[4] = {}, c = 0;
            for (u32 i = 0; i < n; i++) {
                const u32 v = decode_pixel(in_fmt, p + i * in_bytes);
                for (int k = 0; k < 4; k++) sum[k] += v >> (8 * k) & 255;
            }
            for (int k = 0; k < 4; k++) c |= sum[k] / n << (8 * k);
            encode_pixel(out_fmt, c, dst + (from_linear != same_layout ? tiled(x, oy, out_w) : x + oy * out_w) * out_bytes);
        }
}

// (widths and gaps in units of 16 bytes: the low half and the high half)
void copy(u32 from, u32 to, u32 size, u32 in_width_gap, u32 out_width_gap) {
    size &= ~15u;
    const u32 in_gap = (in_width_gap >> 16) * 16, out_gap = (out_width_gap >> 16) * 16;
    const u32 in_width = in_gap ? (in_width_gap & 0xFFFF) * 16 : size, out_width = out_gap ? (out_width_gap & 0xFFFF) * 16 : size;
    if (!size || !in_width || !out_width) return;
    const u8 *src = gptr(from);
    u8 *dst = gptr(to);
    for (u32 in_left = in_width, out_left = out_width; size;) {
        const u32 n = std::min({in_left, out_left, size});
        memmove(dst, src, n);
        src += n, dst += n, size -= n;
        if (!(in_left -= n)) in_left = in_width, src += in_gap;
        if (!(out_left -= n)) out_left = out_width, dst += out_gap;
    }
}
}  // namespace gfx
