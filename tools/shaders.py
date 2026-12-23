#!/usr/bin/env python3
"""Translate the game's vertex shaders to SPIR-V, before the game runs.

Why: the native GPU draws with these; nothing interprets or translates a shader while playing. The game has 4 shader
files (17 programs, straight code with a few ifs), whose names for attributes and constants are kept in the output.
The meaning of each instruction follows picanative's shadergen_vertex.cpp (MIT, github.com/zeranemesis/picanative).

Usage: python3 tools/shaders.py DATA OUT PROGRAM
DATA is the extracted game (tools/extract.py), OUT the folder of its translated code and PROGRAM the built runtime
(build/layton-recomp), which compiles them. Writes OUT/shaders/SHD00n_p.vert, its .spv, and OUT/shaders.c with the list
of programs: attributes, constants and the SPIR-V."""

import argparse
import fnmatch
import mmap
import struct
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parent / "census")]
import extract
import l5

UNIFORM = 0x20  # first constant among the source registers; 0-15 are attributes, 16-31 temporaries
SEMANTICS = {0: "position", 1: "quat", 2: "color", 3: "tex0", 4: "tex0w", 5: "tex1", 6: "tex2", 8: "view"}
# what the fragment shader gets, always the whole set so that any program goes with any fragment shader
VARYINGS = ["color", "tex0", "tex1", "tex2", "normal", "tangent", "view"]
COMPARE = ["==", "!=", "<", "<=", ">", ">="]


@dataclass
class Program:
    name: str
    code: tuple[int, ...]
    descriptors: list[int]
    entry: int
    outputs: list[tuple[int, int, int]] = field(default_factory=list)  # semantic, register, mask
    constants: dict[int, list[float]] = field(default_factory=dict)
    symbols: list[tuple[str, int, int]] = field(default_factory=list)  # name, first and last register


def float24(v: int) -> float:
    sign, exponent, mantissa = v >> 23 & 1, v >> 16 & 0x7F, v & 0xFFFF
    if exponent == 0 and mantissa == 0:
        return -0.0 if sign else 0.0
    return (-1.0 if sign else 1.0) * (1 + mantissa / 65536) * 2.0 ** (exponent - 63)


def text(b: bytes, at: int) -> str:
    return b[at : b.index(b"\0", at)].decode()


def programs(b: bytes, name: str) -> list[Program]:
    """The vertex programs of a DVLB container."""
    count = struct.unpack_from("<I", b, 4)[0]
    dvlp = 8 + 4 * count
    if b[:4] != b"DVLB" or b[dvlp : dvlp + 4] != b"DVLP":
        raise ValueError(f"{name}: not a shader container")
    code_at, code_n, desc_at, desc_n = struct.unpack_from("<4I", b, dvlp + 8)
    code = struct.unpack_from(f"<{code_n}I", b, dvlp + code_at)
    descriptors = [struct.unpack_from("<I", b, dvlp + desc_at + 8 * i)[0] for i in range(desc_n)]
    out = []
    for i in range(count):
        e = struct.unpack_from("<I", b, 8 + 4 * i)[0]
        if b[e : e + 4] != b"DVLE" or b[e + 6] != 0:
            raise ValueError(f"{name}: program {i} is not a vertex shader")
        const_at, const_n, _, _, out_at, out_n, sym_at, sym_n, str_at, _ = struct.unpack_from("<10I", b, e + 0x18)
        p = Program(f"{name}_{i}", code, descriptors, struct.unpack_from("<I", b, e + 8)[0])
        for k in range(const_n):
            kind, reg, *v = struct.unpack_from("<HH4I", b, e + const_at + 20 * k)
            if kind != 2:
                raise ValueError(f"{p.name}: constant of kind {kind}")
            p.constants[reg] = [float24(x) for x in v]
        for k in range(out_n):
            p.outputs.append(struct.unpack_from("<3H", b, e + out_at + 8 * k))
        for k in range(sym_n):
            at, first, last = struct.unpack_from("<IHH", b, e + sym_at + 8 * k)
            p.symbols.append((text(b, e + str_at + at), first, last))
        out.append(p)
    return out


class Translator:
    def __init__(self, p: Program) -> None:
        self.p = p
        self.inputs: set[int] = set()
        # components that may hold an infinity (register, 0-3): only what comes from a reciprocal or an inverse square
        # root. Attributes and constants are positions, colours and matrices: finite, and so are their products and sums
        self.infinite: set[tuple[int, int]] = set()
        self.branches = 0  # ifs around the instruction being translated

    def operand(self, reg: int, index: int, d: int, source: int) -> str:
        shift = (5, 14, 23)[source]
        if reg < 0x10:
            self.inputs.add(reg)
            base = f"v{reg}"
        elif reg < UNIFORM:
            base = f"r[{reg - 0x10}]"
        elif index:
            base = f"cu({reg - UNIFORM} + a.{'xyz'[index - 1]})"
        elif reg - UNIFORM in self.p.constants:
            base = "vec4(" + ", ".join(repr(x) for x in self.p.constants[reg - UNIFORM]) + ")"
        else:
            base = f"u.c[{reg - UNIFORM}]"
        value = base + "." + "".join("xyzw"[d >> shift + 6 - 2 * c & 3] for c in range(4))
        return f"(-{value})" if d >> shift - 1 & 1 else value

    def may_be_infinite(self, reg: int, d: int, source: int) -> list[bool]:
        """Of an operand's four components."""
        shift = (5, 14, 23)[source]
        return [(reg, d >> shift + 6 - 2 * c & 3) in self.infinite for c in range(4)]

    def mark(self, to: int, mask: int, value: list[bool]) -> None:
        """Note which components a write to a temporary register (from 0x10 on) leaves maybe infinite."""
        for c in range(4):
            if mask & 8 >> c and to >= 0x10:
                if value[c]:
                    self.infinite.add((to, c))
                elif not self.branches:
                    self.infinite.discard((to, c))

    @staticmethod
    def product(a: str, b: str, infinite: list[bool]) -> str:
        """The console's 0 * infinity is 0 (mul); where neither operand can be infinite, a plain product is the same."""
        return f"mul({a}, {b})" if any(infinite) else f"({a} * {b})"

    @staticmethod
    def write(reg: int, mask: int, value: str) -> str:
        names = "".join(c for i, c in enumerate("xyzw") if mask & 8 >> i)
        if not names:
            return ""
        to = f"o[{reg}]" if reg < 0x10 else f"r[{reg - 0x10}]"
        return f"{to}.{names} = ({value}).{names};"

    def arithmetic(self, w: int) -> str:
        op = w >> 26
        if op >= 0x30:  # mad (0x38 up) and madi, with the constant as second or third operand
            d, index = self.p.descriptors[w & 0x1F], w >> 22 & 3
            ra, to = w >> 17 & 0x1F, w >> 24 & 0x1F
            a = self.operand(ra, 0, d, 0)
            if op >= 0x38:
                rb, rc = w >> 10 & 0x7F, w >> 5 & 0x1F
                b, c = self.operand(rb, index, d, 1), self.operand(rc, 0, d, 2)
            else:
                rb, rc = w >> 12 & 0x1F, w >> 5 & 0x7F
                b, c = self.operand(rb, 0, d, 1), self.operand(rc, index, d, 2)
            either = [x or y for x, y in zip(self.may_be_infinite(ra, d, 0), self.may_be_infinite(rb, d, 1))]
            self.mark(to, d, [x or y for x, y in zip(either, self.may_be_infinite(rc, d, 2))])
            used = [x and bool(d & 8 >> i) for i, x in enumerate(either)]
            return self.write(to, d, f"{self.product(a, b, used)} + {c}")
        d, index, to = self.p.descriptors[w & 0x7F], w >> 19 & 3, w >> 21 & 0x1F
        if op in (0x18, 0x19, 0x1A, 0x1B):  # the forms with the constant as second operand
            ra, rb = w >> 14 & 0x1F, w >> 7 & 0x7F
            a, b = self.operand(ra, 0, d, 0), self.operand(rb, index, d, 1)
        else:
            ra, rb = w >> 12 & 0x7F, w >> 7 & 0x1F
            a, b = self.operand(ra, index, d, 0), self.operand(rb, 0, d, 1)
        if op in (0x2E, 0x2F):  # cmp
            x, y = COMPARE[w >> 24 & 7], COMPARE[w >> 21 & 7]
            return f"cc = bvec2(({a}).x {x} ({b}).x, ({a}).y {y} ({b}).y);"
        if op == 0x12:  # mova
            return " ".join(f"a.{c} = int(({a}).{c});" for i, c in enumerate("xy") if d & 8 >> i)
        first = self.may_be_infinite(ra, d, 0)
        either = [x or y for x, y in zip(first, self.may_be_infinite(rb, d, 1))]
        if op in (0x01, 0x02, 0x03, 0x18):  # dot products: every component of the result comes from all of them
            product = self.product(a, b, either)
            self.mark(to, d, [any(either)] * 4)
        else:
            product = self.product(a, b, [x and bool(d & 8 >> i) for i, x in enumerate(either)])
            self.mark(to, d, [True] * 4 if op in (0x0E, 0x0F) else first if op in (0x0B, 0x13) else either)
        value = {
            0x00: f"{a} + {b}",
            0x01: f"vec4(sum3({product}))",
            0x02: f"vec4(sum4({product}))",
            0x03: f"vec4(sum3({product}) + ({b}).w)",
            0x08: product,
            0x0B: f"floor({a})",
            0x0C: f"mix({b}, {a}, greaterThan({a}, {b}))",
            0x0D: f"mix({b}, {a}, lessThan({a}, {b}))",
            0x0E: f"vec4(1.0 / ({a}).x)",
            0x0F: f"vec4(inversesqrt(({a}).x))",
            0x13: a,
            0x18: f"vec4(sum3({product}) + ({b}).w)",
        }.get(op)
        if value is None:
            raise ValueError(f"{self.p.name}: instruction {op:#x} not translated")
        return self.write(to, d, value)

    @staticmethod
    def condition(w: int) -> str:
        x, y = (f"cc.{c} == {'true' if w >> bit & 1 else 'false'}" for c, bit in (("x", 25), ("y", 24)))
        return (f"{x} || {y}", f"{x} && {y}", x, y)[w >> 22 & 3]

    def block(self, pc: int, end: int, indent: str) -> list[str]:
        lines = []
        while pc < end:
            w = self.p.code[pc]
            op, dest, count = w >> 26, w >> 10 & 0xFFF, w & 0xFF
            if op == 0x22:  # end
                break
            if op == 0x28:  # if on the condition codes
                lines.append(f"{indent}if ({self.condition(w)}) {{")
                self.branches += 1
                lines += self.block(pc + 1, dest, indent + "    ")
                if count:
                    lines.append(f"{indent}}} else {{")
                    lines += self.block(dest, dest + count, indent + "    ")
                lines.append(f"{indent}}}")
                self.branches -= 1
                pc = dest + count
                continue
            if op != 0x21 and (code := self.arithmetic(w)):  # 0x21: nop
                lines.append(indent + code)
            pc += 1
        return lines

    def glsl(self) -> str:
        body = self.block(self.p.entry, len(self.p.code), "    ")
        names = {first: name for name, first, _ in self.p.symbols}
        out = [f"// {self.p.name}: translated by tools/shaders.py", "#version 450"]
        out += [f"layout(location = {i}) in vec4 v{i};  // {names.get(i, '?')}" for i in sorted(self.inputs)]
        out += [f"// c{a - 16}-c{b - 16}: {name}" for name, a, b in self.p.symbols if a >= 16]
        out.append("layout(set = 0, binding = 0, std140) uniform Constants { vec4 c[96]; float depth_offset; } u;")
        out += [f"layout(location = {i}) out vec4 out_{name};" for i, name in enumerate(VARYINGS)]
        out += [
            "vec4 cu(int i) { return i < 0 || i >= 96 ? vec4(0.0) : u.c[i]; }",
            "// the console's 0 * infinity is 0",
            "vec4 mul(vec4 a, vec4 b) { return mix(a * b, vec4(0.0), equal(min(abs(a), abs(b)), vec4(0.0))); }",
            "float sum3(vec4 v) { return v.x + v.y + v.z; }",
            "float sum4(vec4 v) { return v.x + v.y + v.z + v.w; }",
            "vec3 turn(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + v * q.w); }",
            "void main() {",
            "    vec4 o[16], r[16];",
            "    for (int i = 0; i < 16; i++) o[i] = vec4(0.0, 0.0, 0.0, 1.0), r[i] = o[i];",
            "    ivec3 a = ivec3(0);",
            "    bvec2 cc = bvec2(false);",
            *body,
        ]
        target = {"position": "position", "quat": "quat", "tex0w": "out_tex0"}
        out.append("    vec4 position = vec4(0.0, 0.0, 0.0, 1.0), quat = position;")
        out += [f"    out_{name} = vec4({'1.0' if name == 'color' else '0.0'});" for name in VARYINGS]
        for kind, reg, mask in self.p.outputs:
            name = SEMANTICS[kind]
            to = target.get(name, f"out_{name}")
            from_ = "".join(c for i, c in enumerate("xyzw") if mask >> i & 1)
            to_ = "z" if name == "tex0w" else "xyzw"[: len(from_)]
            out.append(f"    {to}.{to_} = o[{reg}].{from_};")
        out += [
            "    out_color = min(abs(out_color), vec4(1.0));",
            "    // the quaternion's axes, not itself: q and -q are the same turn, but halfway between them there is none",
            "    quat = length(quat) > 0.0 ? normalize(quat) : vec4(0.0, 0.0, 0.0, 1.0);",
            "    out_normal.xyz = turn(quat, vec3(0.0, 0.0, 1.0));",
            "    out_tangent.xyz = turn(quat, vec3(1.0, 0.0, 0.0));",
            "    // the console's depth goes from 0 to -w",
            "    gl_Position = vec4(position.xy, u.depth_offset * position.w - position.z, position.w);",
            "}",
        ]
        return "\n".join(out) + "\n"


def source(found: list[tuple[Program, set[int], bytes]]) -> str:
    """The C table of the programs (runtime/cpu.h's GuestShader), built into the game's code module."""
    out = ["// The game's vertex programs. Written by tools/shaders.py: do not edit.", '#include "guest.h"', ""]
    for p, _, spv in found:
        words = struct.unpack(f"<{len(spv) // 4}I", spv)
        out.append(f"static const u32 {p.name}_spirv[] = {{{','.join(hex(w) for w in words)}}};")
        items = ", ".join(f'{{"{n}", {a - 16}, {b - 16}}}' for n, a, b in p.symbols if a >= 16)
        out.append(f"static const GuestShaderSymbol {p.name}_symbols[] = {{{items}}};")
    out.append("const GuestShader guest_shaders[] = {")
    for p, inputs, _ in found:
        n, index = p.name, p.name.split("_")[1]
        mask = sum(1 << i for i in inputs)
        out.append(
            f'    {{"{n}", {len(p.code)}, {index}, {mask:#x}, {n}_symbols, sizeof {n}_symbols / sizeof *{n}_symbols, '
            f"{n}_spirv, sizeof {n}_spirv}},"
        )
    out += ["};", f"const u32 guest_shader_count = {len(found)};", ""]
    return "\n".join(out)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("data")
    ap.add_argument("out", type=Path)
    ap.add_argument("program", type=Path)
    args = ap.parse_args()
    with open(args.data + "/romfs.bin", "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as img:
        at, length = next((o, n) for path, o, n in extract.romfs_files(img) if path == "vs1.fa")
        fa = img[at : at + length]
    _, off, size, *_ = next(e for e in l5.archive(fa) if e[0] == 1)  # the shaders are in the package of file 1
    glsl = args.out / "shaders"
    glsl.mkdir(parents=True, exist_ok=True)
    found, paths = [], []
    for name, data in sorted(l5.package(fa[off : off + size])):
        if not fnmatch.fnmatch(name, "SHD*.shdc"):
            continue
        for p in programs(l5.unpack(data), name.split(".")[0]):
            t = Translator(p)
            path = glsl / f"{p.name}.vert"
            path.write_text(t.glsl())
            found.append((p, t.inputs))
            paths.append(path)
    if not found:
        sys.exit("no shaders found")
    subprocess.run([args.program, "--compile-shaders", glsl], check=True, timeout=300)
    spirv = [p.with_suffix(".spv").read_bytes() for p in paths]
    (args.out / "shaders.c").write_text(source([(p, i, s) for (p, i), s in zip(found, spirv, strict=True)]))
    print(f"{len(found)} programs, {sum(map(len, spirv))} bytes of SPIR-V")


if __name__ == "__main__":
    main()
