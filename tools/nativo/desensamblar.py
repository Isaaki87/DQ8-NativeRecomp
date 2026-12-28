# SPDX-License-Identifier: Apache-2.0
"""Desensambla el ELF PAL del usuario, o un overlay, con las instrucciones del EE que hacen falta para seguir el tiempo.

    python tools/nativo/desensamblar.py DIRECCION_HEX INSTRUCCIONES [OVERLAY.BIN]

Es de lectura: no copia nada del juego."""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
R = "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split()
LOADS = {32: "lb", 33: "lh", 34: "lwl", 35: "lw", 36: "lbu", 37: "lhu", 38: "lwr", 39: "lwu", 40: "sb", 41: "sh", 42: "swl", 43: "sw", 46: "swr", 55: "ld", 63: "sd",
         26: "ldl", 27: "ldr", 44: "sdl", 45: "sdr", 30: "lq", 31: "sq", 49: "lwc1", 57: "swc1", 54: "lqc2", 62: "sqc2"}
SPECIAL = {33: "addu", 35: "subu", 36: "and", 37: "or", 38: "xor", 39: "nor", 42: "slt", 43: "sltu", 45: "daddu", 47: "dsubu", 24: "mult", 25: "multu", 26: "div", 27: "divu", 10: "movz", 11: "movn",
           32: "add", 34: "sub", 4: "sllv", 6: "srlv", 7: "srav"}
SHIFT = {0: "sll", 2: "srl", 3: "sra", 56: "dsll", 58: "dsrl", 59: "dsra", 60: "dsll32", 62: "dsrl32", 63: "dsra32"}
FP = {0: "add.s", 1: "sub.s", 2: "mul.s", 3: "div.s", 28: "madd.s", 29: "msub.s", 40: "max.s", 41: "min.s", 22: "rsqrt.s"}
ACC = {24: "adda.s", 25: "suba.s", 26: "mula.s", 30: "madda.s", 31: "msuba.s"}
CMP = {48: "c.f.s", 50: "c.eq.s", 52: "c.lt.s", 54: "c.le.s"}


def decode(w, pc=0):
    op, s, t, d, sh, f = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, w & 63
    i = (w & 0xFFFF) - ((w & 0x8000) << 1)
    to = pc + 4 + i * 4
    if w == 0:
        return "nop"
    if op == 0:
        if f in SHIFT: return f"{SHIFT[f]} {R[d]}, {R[t]}, {sh}"
        if f == 8: return f"jr {R[s]}"
        if f == 9: return f"jalr {R[s]}"
        if f in (16, 18): return f"{'mfhi' if f == 16 else 'mflo'} {R[d]}"
        if f in SPECIAL: return f"move {R[d]}, {R[s]}" if t == 0 and f in (33, 37, 45) else f"{SPECIAL[f]} {R[d]}, {R[s]}, {R[t]}"
    if op == 1 and t in (0, 1, 2, 3, 16, 17): return f"{ {0: 'bltz', 1: 'bgez', 2: 'bltzl', 3: 'bgezl', 16: 'bltzal', 17: 'bgezal'}[t]} {R[s]}, {to:x}"
    if op in (2, 3): return f"{'j' if op == 2 else 'jal'} {(pc & 0xF0000000) | (w & 0x3FFFFFF) << 2:x}"
    if op in (4, 5, 20, 21): return f"{ {4: 'beq', 5: 'bne', 20: 'beql', 21: 'bnel'}[op]} {R[s]}, {R[t]}, {to:x}"
    if op in (6, 7, 22, 23): return f"{ {6: 'blez', 7: 'bgtz', 22: 'blezl', 23: 'bgtzl'}[op]} {R[s]}, {to:x}"
    if op == 15: return f"lui {R[t]}, {w & 0xFFFF:#x}"
    if op in (8, 9, 10, 11, 24, 25): return f"li {R[t]}, {i}" if s == 0 and op in (9, 25) else f"{ {8: 'addi', 9: 'addiu', 10: 'slti', 11: 'sltiu', 24: 'daddi', 25: 'daddiu'}[op]} {R[t]}, {R[s]}, {i:#x}"
    if op in (12, 13, 14): return f"{ {12: 'andi', 13: 'ori', 14: 'xori'}[op]} {R[t]}, {R[s]}, {w & 0xFFFF:#x}"
    if op in LOADS: return f"{LOADS[op]} {('f%d' % t) if op in (49, 57) else ('vf%d' % t) if op in (54, 62) else R[t]}, {i:#x}({R[s]})"
    if op == 17:
        if s == 0: return f"mfc1 {R[t]}, f{d}"
        if s == 4: return f"mtc1 {R[t]}, f{d}"
        if s == 8: return f"{ {0: 'bc1f', 1: 'bc1t', 2: 'bc1fl', 3: 'bc1tl'}.get(t, 'bc1?')} {to:x}"
        if s == 20 and f == 32: return f"cvt.s.w f{sh}, f{d}"
        if s == 16:
            if f in FP: return f"{FP[f]} f{sh}, f{d}, f{t}"
            if f in ACC: return f"{ACC[f]} f{d}, f{t}"
            if f in CMP: return f"{CMP[f]} f{d}, f{t}"
            if f == 4: return f"sqrt.s f{sh}, f{t}"
            if f in (5, 6, 7, 36): return f"{ {5: 'abs.s', 6: 'mov.s', 7: 'neg.s', 36: 'cvt.w.s'}[f]} f{sh}, f{d}"
    return f".word {w:08x}"


class Image:
    """Palabras de un ejecutable por direccion."""

    def __init__(self, path):
        data = Path(path).read_bytes()
        self.segments = []
        if data[:4] == b"\x7fELF":
            at, count = struct.unpack_from("<I", data, 28)[0], struct.unpack_from("<H", data, 44)[0]
            for n in range(count):
                kind, offset, address, _, size = struct.unpack_from("<5I", data, at + 32 * n)
                if kind == 1:
                    self.segments.append((address, data[offset:offset + size]))
        else:  # MWo3: cabecera de 64 bytes y carga en la direccion que declara, cabecera incluida
            self.segments.append((struct.unpack_from("<I", data, 8)[0], data))

    def word(self, a):
        for base, data in self.segments:
            if base <= a and a + 4 <= base + len(data):
                return struct.unpack_from("<I", data, a - base)[0]
        return None


def main():
    image = Image(sys.argv[3] if len(sys.argv) > 3 else ROOT / "generated/SLES_539.74.elf")
    start = int(sys.argv[1], 16)
    for a in range(start, start + 4 * int(sys.argv[2]), 4):
        w = image.word(a)
        print(f"{a:x}: {'?' if w is None else decode(w, a)}")


if __name__ == "__main__":
    main()
