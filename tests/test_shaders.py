"""tools/shaders.py keeps the console's "0 * infinity is 0" only where an infinity can reach: after a reciprocal or an inverse
square root. No game needed: the programs are made here."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import shaders

XYZW = 0b00011011
ALL = 0xF | XYZW << 5 | XYZW << 14 | XYZW << 23  # write every component, read each operand in order
X_ONLY, Y_ONLY = ALL & ~0xF | 0x8, ALL & ~0xF | 0x4
MUL, RSQ, MOV = 0x08, 0x0F, 0x13
R0, R1, R2 = 0x10, 0x11, 0x12  # temporaries; below 0x10, attributes


def op(code: int, to: int, a: int, b: int = 0, descriptor: int = 0) -> int:
    return code << 26 | to << 21 | a << 12 | b << 7 | descriptor


class Infinity(unittest.TestCase):
    def translate(self, *words: int) -> list[str]:
        t = shaders.Translator(shaders.Program("test", list(words), [ALL, X_ONLY, Y_ONLY], 0))
        return [t.arithmetic(w) for w in words]

    def test_attributes_are_finite(self) -> None:
        self.assertNotIn("mul(", self.translate(op(MUL, R0, 0, 1))[0])

    def test_after_an_inverse_square_root(self) -> None:
        self.assertIn("mul(", self.translate(op(RSQ, R0, 0), op(MUL, R1, 1, 0x10))[1])

    def test_through_a_copy_and_a_product(self) -> None:
        lines = self.translate(op(RSQ, R0, 0), op(MOV, R1, R0), op(MUL, R2, R1, 1), op(MUL, R0, R2, 1))
        self.assertIn("mul(", lines[2])
        self.assertIn("mul(", lines[3])

    def test_a_finite_write_clears_it(self) -> None:
        self.assertNotIn("mul(", self.translate(op(RSQ, R0, 0), op(MOV, R0, 1), op(MUL, R1, R0, 1))[2])

    def test_only_the_components_used(self) -> None:
        x = op(RSQ, R0, 0, descriptor=1)  # only r0.x may be infinite
        self.assertIn("mul(", self.translate(x, op(MUL, R1, R0, 1, descriptor=1))[1])
        self.assertNotIn("mul(", self.translate(x, op(MUL, R1, R0, 1, descriptor=2))[1])

    def test_a_write_inside_an_if_does_not_clear_it(self) -> None:
        t = shaders.Translator(shaders.Program("test", [], [ALL], 0))
        t.arithmetic(op(RSQ, R0, 0))
        t.branches = 1
        t.arithmetic(op(MOV, R0, 1))
        t.branches = 0
        self.assertIn("mul(", t.arithmetic(op(MUL, R1, R0, 1)))


if __name__ == "__main__":
    unittest.main()
