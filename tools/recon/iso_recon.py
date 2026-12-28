#!/usr/bin/env python3
"""Reconocimiento de solo lectura de la ISO PAL de Dragon Quest VIII.

No extrae ni escribe datos del juego: solo metadatos (nombres, tamaños, sectores,
hashes y recuentos). Uso:

    python -I tools/recon/iso_recon.py ISO/DQVIII.iso [--json salida.json]
"""
import argparse, collections, hashlib, json, os, re, struct, sys

SECTOR = 2048
ELF_NAME = "SLES_539.74"


class Iso:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.size = os.path.getsize(path)
        pvd = self.read(16, SECTOR)
        if pvd[1:6] != b"CD001":
            raise SystemExit("No es una imagen ISO9660 de 2048 bytes por sector")
        self.blocks = struct.unpack_from("<I", pvd, 80)[0]
        self.date = pvd[813:829].decode("ascii", "replace")
        self.files = {}
        self._walk(*struct.unpack_from("<I4xI", pvd, 158), "")

    def read(self, lba, size, skip=0):
        self.f.seek(lba * SECTOR + skip)
        return self.f.read(size)

    def _walk(self, lba, size, base):
        b, i = self.read(lba, size), 0
        while i < size:
            n = b[i]
            if n == 0:
                i = (i // SECTOR + 1) * SECTOR
                continue
            ext, ln = struct.unpack_from("<I4xI", b, i + 2)
            name = b[i + 33:i + 33 + b[i + 32]]
            if name not in (b"\0", b"\1"):
                p = base + "/" + name.decode("latin1").split(";")[0]
                if b[i + 25] & 2:
                    self._walk(ext, ln, p)
                else:
                    self.files[p] = (ext, ln)
            i += n

    def get(self, path):
        return self.read(*self.files[path])


def parse_hd6(b):
    """Índice HD6: cabecera de 13 u32, fragmentos de texto, nombres y entradas de 64 bits.

    Entrada: bits 0-17 desplazamiento del nombre, 18-39 sector, 40-63 tamaño / 16.
    Nombre: índices de fragmento (1 byte si < 0x80; si no, 7 bits bajos + byte alto << 7).
    """
    h = struct.unpack_from("<13I", b)
    assert b[:4] == b"HD6\0" and h[12] == len(b)
    frags = b[h[1]:h[1] + h[2]].split(b"\0")
    names, table = b[h[5]:h[5] + h[6]], b[h[10]:h[12]]
    out = []
    for (v,) in struct.iter_unpack("<Q", table):
        p, parts = v & 0x3FFFF, []
        while names[p]:
            c = names[p]; p += 1
            if c & 0x80:
                c = (c & 0x7F) | names[p] << 7; p += 1
            parts.append(frags[c].decode("latin1"))
        out.append(("".join(parts), v >> 18 & 0x3FFFFF, (v >> 40) * 16))
    return out


def scan_vu(blob, base):
    """Regiones con densidad de pares VU: NOP superior 0x000002FF o inferior 0x8000033C."""
    w = struct.unpack("<%dI" % (len(blob) // 4), blob[:len(blob) // 4 * 4])
    hits = [i for i in range(len(w) - 1) if w[i] == 0x8000033C or w[i] == 0x000002FF]
    regs, start, last, n = [], None, None, 0
    for i in hits:
        if start is None or i - last > 64:
            if n >= 12:
                regs.append((start, last, n))
            start, n = i, 0
        last, n = i, n + 1
    if n >= 12:
        regs.append((start, last, n))
    return [{"inicio": hex(base + a * 4), "fin": hex(base + b * 4), "bytes": (b - a) * 4,
             "nops": n} for a, b, n in regs]


def ee_stats(blob, base, end):
    c = collections.Counter()
    w = struct.unpack("<%dI" % ((end - base) // 4), blob[:(end - base) // 4 * 4])
    for x in w:
        o = x >> 26
        if x == 0x03E00008: c["jr_ra"] += 1
        elif o == 0 and x & 0x3F == 8: c["jr_registro"] += 1
        elif o == 0 and x & 0x3F == 9: c["jalr"] += 1
        elif o == 3: c["jal"] += 1
        elif o == 0x12:
            c["cop2"] += 1
            if x >> 25 & 1 and x & 0x3F in (0x38, 0x39): c["vcallms"] += 1
        elif o == 0x11: c["cop1"] += 1
        elif o == 0x1C: c["mmi"] += 1
        elif o in (0x36, 0x3E): c["lqc2_sqc2"] += 1
        elif x == 0x0000000C: c["syscall"] += 1
    return dict(sorted(c.items()))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("iso"); ap.add_argument("--json")
    ap.add_argument("--hash-iso", action="store_true", help="SHA-256 de toda la imagen (lento)")
    a = ap.parse_args()
    iso = Iso(a.iso)
    cnf = iso.get("/SYSTEM.CNF").decode("ascii", "replace")
    r = {"iso": {"bytes": iso.size, "sectores": iso.blocks, "fecha_volumen": iso.date},
         "system_cnf": [x.strip() for x in cnf.splitlines() if x.strip()]}
    if ELF_NAME not in cnf or "PAL" not in cnf:
        print("AVISO: no es la edición PAL SLES-53974", file=sys.stderr)
        return 2
    if a.hash_iso:
        h = hashlib.sha256(); iso.f.seek(0)
        while b := iso.f.read(1 << 22): h.update(b)
        r["iso"]["sha256"] = h.hexdigest()
    elf = iso.get("/" + ELF_NAME)
    eh = struct.unpack_from("<16sHHIIIIIHHHHHH", elf)
    ph = [struct.unpack_from("<8I", elf, eh[5] + i * 32) for i in range(eh[10])]
    text = elf[ph[0][1]:ph[0][1] + ph[0][4]]
    va = ph[0][2]
    last = max(m.start() for m in re.finditer(rb"\x08\x00\xe0\x03", text) if m.start() % 4 == 0)
    r["elf"] = {"nombre": ELF_NAME, "bytes": len(elf), "sha256": hashlib.sha256(elf).hexdigest(),
                "entrada": hex(eh[4]), "flags": hex(eh[7]),
                "segmentos": [{"va": hex(p[2]), "fichero": p[4], "memoria": p[5]} for p in ph],
                "codigo_hasta_aprox": hex(va + last + 8),
                "instrucciones_ee": ee_stats(text, va, va + last + 8),
                "compilador": elf[-0x400:].split(b"MW ")[-1][:24].decode("latin1") if b"MW MIPS" in elf else None,
                "regiones_vu": scan_vu(text, va)}
    ov = []
    for p in sorted(x for x in iso.files if x.startswith("/BIN/")):
        b = iso.get(p)
        m, oid, load, tx, da, bss, i0, i1 = struct.unpack_from("<4s7I", b)
        body = b[64:]
        ov.append({"fichero": p, "magia": m.decode("latin1"), "id": oid, "carga": hex(load), "texto": tx,
                   "datos": da, "bss": bss, "init_estatico": [hex(i0), hex(i1)],
                   "sha256": hashlib.sha256(b).hexdigest(),
                   "cuadra_tamano": 64 + tx + da == len(b),
                   "instrucciones_ee": ee_stats(body, load, load + min(tx, len(body))),
                   "regiones_vu": scan_vu(body, load)})
    r["overlays"] = ov
    irx = []
    for p in sorted(x for x in iso.files if x.startswith("/MODULES/")):
        b = iso.get(p)
        v = re.findall(rb"PsII[a-z0-9_]+ *\d{4}", b)
        imp = sorted({m.group(1).strip(b"\0").decode("latin1") for m in
                      re.finditer(rb"\x00\x00\xe0\x41\0{4}..\0\0([a-z0-9_\0]{8})", b, re.S)})
        irx.append({"fichero": p, "bytes": len(b), "sha256": hashlib.sha256(b).hexdigest(),
                    "version": v[-1].decode() if v and "IOPRP" not in p else None, "importa": imp})
    r["iop"] = irx
    r["contenedores"] = {}
    for idx, dat in (("/DATA.HD6", "/DATA.DAT"), ("/DATA2.HD6", "/DATA2.DAT")):
        es = parse_hd6(iso.get(idx)); lba, size = iso.files[dat]
        es = [e for e in es if e != ("", 0, 0)]  # el índice lleva un centinela vacío
        ext, dirs, magic = {}, {}, {}
        order = sorted(es, key=lambda e: e[1])
        bad = sum(1 for x, y in zip(order, order[1:]) if x[1] * SECTOR + x[2] > y[1] * SECTOR)
        bad += sum(1 for e in es if e[1] * SECTOR + e[2] > size)
        for n, s, z in es:
            k = os.path.splitext(n)[1].lower() or "(sin)"
            x = ext.setdefault(k, [0, 0]); x[0] += 1; x[1] += z
            d = re.split(r"[\\/]", n)[0].lower() if re.search(r"[\\/]", n) else "(raíz)"
            y = dirs.setdefault(d, [0, 0]); y[0] += 1; y[1] += z
            if magic.setdefault(k, collections.Counter()).total() < 40 and z:
                magic[k][iso.read(lba + s, 4).hex()] += 1
        fmt = collections.Counter()
        for n, s, z in es:
            if n.lower().endswith((".mwv", ".wav")) and z >= 64:
                q = iso.read(lba + s, 64)
                if q[:4] == b"RIFF" and q[12:16] == b"fmt ":
                    tag, ch, hz, bps, al = struct.unpack_from("<HHIIH", q, 20)
                    fmt[f"etiqueta 0x{tag:04X}, {ch} canal(es), {hz} Hz, bloque {al}"] += 1
        r["contenedores"][dat] = {
            "formatos_wave": dict(fmt.most_common()),
            "entradas": len(es), "bytes_utiles": sum(e[2] for e in es), "bytes_fichero": size,
            "solapes_o_fuera": bad, "nombres_no_imprimibles": sum(not e[0].isprintable() for e in es),
            "extensiones": {k: {"n": v[0], "bytes": v[1], "magias": dict(magic[k].most_common(3))}
                            for k, v in sorted(ext.items(), key=lambda t: -t[1][1])},
            "directorios": {k: {"n": v[0], "bytes": v[1]} for k, v in sorted(dirs.items(), key=lambda t: -t[1][1])[:20]}}
    mv = {p: z for p, (_, z) in iso.files.items() if p.startswith("/MOVIE/")}
    r["video"] = {"n": len(mv), "bytes": sum(mv.values()), "pares_w": sum(p[:-4] + "_W.MVI" in mv for p in mv)}
    s = json.dumps(r, ensure_ascii=False, indent=1)
    if a.json:
        with open(a.json, "w", encoding="utf-8", newline="\n") as o: o.write(s + "\n")
    else:
        sys.stdout.reconfigure(encoding="utf-8"); print(s)
    return 0


if __name__ == "__main__":
    sys.exit(main())
