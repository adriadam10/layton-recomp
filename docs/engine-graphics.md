# The engine's graphics layer

What the native renderer (`runtime/gfx/`) reads instead of the graphics chip's commands. Addresses are those of the European
release.

## Drawing object, `0x39FAF0`

| Field | What it is |
|---|---|
| `+0x258`, `+0x25C` | Current shader program; what is asked for goes to `+0x4D0`, `+0x4D4` |
| `+0x2E0` | Drawing state asked for (table below); the one applied is at `+0x2748` |
| `+0x2410` | Current vertex buffer |
| `+0x2C00` | Mask of pending changes: bit 0 the program, 1 its pair, 4 `+0x540`, 12 `+0x5E4` |

To draw, `0x20B08C(object, vertices, indices, count, ...)`: the index buffer has the primitive at `+0xC` (4 triangles, 5 strip, 6
fan, `0x6010` geometry; `0x2FB188`) and the address of its data at `+0x10`. With a *count* of 0 it draws nothing.

Recorded groups: each eye is drawn on its own. The first one really draws and the engine keeps its commands; the second repeats
them. `0x2EE570(object, group)` looks at `group+4`: if it is not 0, it repeats (`0x2029A8`) and returns 0; if it is 0, it starts
recording (`0x2F4208`) and returns 1, and the caller draws and closes with `0x2EE42C(object, ..., group)`. These are the saved
command functions of Nintendo's SDK; between the eyes only constants set outside the group change.

## Drawing state (from `0x300D60`)

| Field | Bits | What it is |
|---|---|---|
| `+0` | 0 to 3 | Write red, green, blue and alpha |
| `+1` | 0-1 / 2-3 | Write depth / stencil. Without its test enabled nothing is written |
| `+2` | 2-3 / 4-5 / 6-7 | Blending / alpha test / depth test: enabled |
| `+3` | 2-3 / 6-7 | Stencil enabled / face culling enabled |
| `+4` | 0-3 / 4-9 / 10-15 | Colour blending: equation, source factor, destination factor |
| `+6` | 0-3 / 4-9 / 10-15 | Alpha blending: the same |
| `+8` | 0-3 / 4-7 | Function of the alpha test / of the depth test |
| `+9` | 0-3 / 4-7 | Stencil function / operation on failure |
| `+0xA` | 0-3 / 4-7 | The other stencil operations |
| `+0xC` | 0-9 / 10-17 / 20-27 / 30-31 | Reference of the alpha test / of the stencil / stencil mask / culled face |

These are enumerations of the engine. The tables at `0x362618` (comparisons), `0x362620` (equation), `0x362628` (factors) and
`0x362630` (stencil) turn them into the chip's values: a pointer and a count, filled in at startup, so their values are not in the
executable as such.

Depth (`0x30EAA4`, `+0x252C+0x200`): `+0` other than 0 is depth by w (not done); `+0xC` offset, in units of `+0x18` bits; `+0x10`
and `+0x14` near and far; `+0x1A` kind of fragment (0 normal; the others, not done). The viewport always starts at 0, 0 and is its
own scissor (`0x2FC530`).

## Vertices and indices

Vertex buffer: at `+8` there are 10 attributes of 4 bytes (position, colour, normal, tangent, 3 textures, 3 of its own): type,
offset, components and flags (2: it comes in the buffer; 1: a fixed value, at `[+0x48]` plus the offset). Types resolve with
`0x33E4A0` (format: `0x1400` byte, `0x1402` short, `0x1406` float) and `0x33E3F8` (how many). They follow each other in the order
of the list. The data has two halves, `+0x40` and `+0x44`; `+0x5C` says which one is written, and drawing swaps them if `+0x58` or
`+0x5A` ask for it (`0x300A24`). Indices: 16 bits, at `+0x10` of their buffer.

## Textures

Slots 0 to 2 of the drawing object, at `+0x264` every `0x20`: a pointer to the texture. In the texture: data at `+0x38`, plus
`0xAC` times the copy index at `+0x735` (up to 6; videos rotate through them); format at `+0x14` (tables `0x33E100` and
`0x33E150`); width and height at `+0x460` and `+0x462` (the other way round if `+0x480` has bit 1); filter at `+0x484`, wrapping at
`+0x485`, border at `+0x48C`. Mip levels: how many at `+0x1F`, one after another; their bias, `+0x488` plus `0x39FAF0+0x1CC`.
Filter: bit 0 when magnifying; when minifying, 0-1 nearest, 2-3 linear, 4-5 between levels, 6-7 both. A texture can be a target
already drawn: its address tells.

## Texture combiners

The object is at `+0x25C` (asked for, `+0x4D4`): `+4` leads to its stages, of 16 bytes, and `+0xC` says how many; the rest let the
previous one through. `0x22BFB0` reads it:

| Byte | Low bits (0-3) | High bits (4-7) |
|---|---|---|
| 0, 1 | Colour operands 1 and 3 | Colour operand 2; colour source 1 |
| 2 | Colour source 2 | Colour source 3 |
| 3, 7 | Colour operation / alpha operation | 4-5 scale; 6-7 whether the buffer takes the previous stage's result (seen in the next one) |
| 4, 5 | Alpha operands 1 and 3 | Alpha operand 2; alpha source 1 |
| 6 | Alpha source 2 | Alpha source 3 |
| 8 to 11 | Constant colour: alpha, blue, green, red | |
| 12 to 15 | Initial colour of the buffer, the same way; only in the first one | |

The enumerations resolve with tables the engine fills in at startup (a pointer to bytes and a count): sources `0x3625F8`, operands
`0x3625E8` (colour) and `0x3625F0` (alpha), operations `0x362600`, buffer `0x362608`, scales `0x362610`.

## Target

`+0x234` is the surface: colour at `+0x10`, depth at `+0x24`, width and height at `+4` and `+6` (16 bits). The viewport, at
`+0x1114`, is upright; the console's screens, and the targets, lie on their side.

## Shaders and constants

Four files in the whole game, in the first package of `vs1.fa`, with 17 programs; `tools/shaders.py` turns them into SPIR-V.
`0x187330(object, ...)` loads one: the container is the first argument on the stack and the program's index the second. The
constants are in the program's object, at `+0xA8C`, 16 bytes each, and are set by identifier with
`0x20B65C(program, which, count, data)`.

## Light and fog

`0x20B1D0` gets the resolved state at `+0x252C`: light material at `+0x264`, eight lights from `+0x290` every `0x68`, fog at
`+0x268`. `0x30EC40`, `0x30F01C`, `0x1FBFEC` and `0x30CDA4` translate it.

Fog (drawn): colour at `+0` (3 floats), enabled if `+0xC` is `0xB60`, counted from the back if `+0x10` is 1, and at `+0x14` the
table: 129 floats from its `+4`, how much of the drawing is left at each depth.

Light (drawn, `runtime/gfx/light.cpp`). The state starts at `0x39FAF0+0x252C`; M is the material (`[+0x264]`), L each light
(`+0x290 + 0x68*i`):

| Where | What it is |
|---|---|
| state `+0x280`, `+0x284` | Light enabled; ambient of the scene, 3 floats |
| L `+0`, `+0xC`, `+0x18`, `+0x24` | Ambient, diffuse, specular 0 and 1: 3 floats each, times the material's colour |
| L `+0x30`, `+0x40` | Position or direction; direction of the spotlight, which is negated |
| L `+0x3C` | 0: it is a direction, not a position |
| L `+0x4E` (16 bits) | Light in use |
| L `+0x4C` (16 bits), `+0x54`, `+0x64` | It is a spotlight; it fades with distance; the shadow affects it |
| L `+0x5C`, `+0x60` | Fading: the table is read at distance times `+0x60` plus `+0x5C` |
| L `+0x65`, `+0x66`, `+0x67` | Geometric factor in specular 0 and 1; it lights both faces |
| M `+8`, `+0xB`, `+0xE`, `+0x11`, `+0x14` | Ambient, diffuse, emission, specular 0 and 1: 3 bytes each, blue first |
| M `+0x18` to `+0x1C` | Shadow: texture, inverted, on the first light, on the second, on alpha |
| M `+0x1D` to `+0x1F` | Bump: rebuild z, texture, 1 normal or 2 tangent |
| M `+0x20`, `+0x21` | No highlight where light does not reach; which alpha fresnel goes to (bit 0 first, 1 second) |
| M `+0x28` | Bits 0-3 kind of light (which tables it takes); 5, 6 and 7 enable d0, d1 and reflection |
| M `+0x29`, `+0x30`, `+0x37` | 7 bytes each, one per table (d0, d1, spotlight, fresnel, red, green, blue): absolute value, which angle it looks at, scale |

Total ambient: emission plus the scene's ambient times the material's.

Tables in use: 22 pointers at `0x39FAF0+0x300` (d0, d1, fresnel, blue, green, red, 8 of spotlights, 8 of distance). In each table,
256 values from `+4`, and how much each one changes up to the next from `+0x404` (floats). Without absolute value, the second half
is that of negative angles. Vertices bring the normal as a quaternion; the vertex shader takes its axes, because q and -q are the
same turn and halfway between the two there is none.
