"""Prueba el lector del índice HD6 con un índice sintético, sin datos del juego."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools" / "recon"))
from iso_recon import parse_hd6, scan_vu  # noqa: E402


class Recon(unittest.TestCase):
    def test_hd6(self):
        # 200 fragmentos: el 150 obliga a usar un índice de dos bytes.
        frags = [b""] + [b"f%d" % i for i in range(1, 200)]
        texto = b"\0".join(frags)
        nombres = bytes([0, 1, 2, 0, (150 & 0x7F) | 0x80, 150 >> 7, 0])
        entradas = [(0, 0, 0), (1, 3, 5), (4, 0x3FFFFF, 0xFFFFFF)]
        tabla = b"".join(struct.pack("<Q", n | s << 18 | t << 40) for n, s, t in entradas)
        a = 52; b = a + len(texto); c = b + len(nombres); fin = c + len(tabla)
        cab = b"HD6\0" + struct.pack("<12I", a, len(texto), 200, 0, b, len(nombres), 0, 16, 3, c, 0, fin)
        self.assertEqual(parse_hd6(cab + texto + nombres + tabla),
                         [("", 0, 0), ("f1f2", 3, 80), ("f150", 0x3FFFFF, 0xFFFFFF * 16)])

    def test_region_vu(self):
        ruido = struct.pack("<100I", *range(100))
        vu = struct.pack("<II", 0x8000033C, 0x000002FF) * 20
        r = scan_vu(ruido + vu + ruido, 0x1000)
        self.assertEqual(len(r), 1)
        self.assertEqual(r[0]["inicio"], hex(0x1000 + 400))
        self.assertEqual(scan_vu(ruido, 0), [])


if __name__ == "__main__":
    unittest.main()
