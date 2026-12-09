#!/usr/bin/env python3
"""
Verificador independiente de paquetes RPM: aplica las comprobaciones estructurales que hace rpm
al leer un paquete (magia, regiones, alineación, offsets crecientes y dentro de rango, tamaños,
resúmenes MD5/SHA1/SHA256, resumen de la carga) y extrae la carga cpio comparándola con la lista
de archivos de la cabecera. Uso: verify-rpm.py paquete.rpm
"""
import gzip, hashlib, struct, sys

TYPESIZE = {0: 0, 1: 1, 2: 1, 3: 2, 4: 4, 5: 8}
ALIGN = {3: 2, 4: 4, 5: 8}


def fail(msg):
    print("ERROR:", msg); sys.exit(1)


def read_header(buf, off, region_tag):
    if buf[off:off + 8] != b"\x8e\xad\xe8\x01\0\0\0\0":
        fail("magia de cabecera incorrecta en %d" % off)
    nindex, hsize = struct.unpack(">ii", buf[off + 8:off + 16])
    if not (0 < nindex < 0x10000 and 0 < hsize < 256 * 1024 * 1024):
        fail("tamaños de cabecera absurdos")
    idx_off = off + 16
    data_off = idx_off + 16 * nindex
    data = buf[data_off:data_off + hsize]
    entries = [struct.unpack(">iiii", buf[idx_off + 16 * i: idx_off + 16 * i + 16]) for i in range(nindex)]
    # región
    tag, typ, roff, cnt = entries[0]
    if tag != region_tag or typ != 7 or cnt != 16:
        fail("entrada de región incorrecta: %r" % (entries[0],))
    if roff + 16 != hsize:
        fail("el trailer de la región no está al final de los datos")
    ttag, ttyp, toff, tcnt = struct.unpack(">iiii", data[roff:roff + 16])
    if ttag != region_tag or ttyp != 7 or tcnt != 16 or toff != -16 * nindex:
        fail("trailer de región incorrecto: %r" % ((ttag, ttyp, toff, tcnt),))
    # resto de entradas: ordenadas, alineadas, crecientes, dentro de rango
    values, end, prev_tag = {}, 0, -1
    for tag, typ, o, cnt in entries[1:]:
        if tag <= prev_tag:
            fail("etiquetas no ordenadas (%d)" % tag)
        prev_tag = tag
        if typ < 0 or typ > 9 or cnt <= 0:
            fail("tipo/cuenta inválidos en %d" % tag)
        if o % ALIGN.get(typ, 1):
            fail("desalineado: etiqueta %d" % tag)
        if o < end or o >= roff:
            fail("offset fuera de orden o de rango: etiqueta %d" % tag)
        if typ in (6, 8, 9):
            p = o
            strs = []
            for _ in range(1 if typ == 6 else cnt):
                z = data.index(b"\0", p)
                strs.append(data[p:z].decode()); p = z + 1
            values[tag] = strs[0] if typ == 6 else strs
            ln = p - o
        elif typ == 7:
            values[tag] = data[o:o + cnt]; ln = cnt
        else:
            sz = TYPESIZE[typ]; ln = sz * cnt
            fmt = {1: "B", 2: "B", 3: "H", 4: "I", 5: "Q"}[typ]
            values[tag] = list(struct.unpack(">%d%s" % (cnt, fmt), data[o:o + ln]))
        if typ == 6 and cnt != 1:
            fail("STRING con cuenta distinta de 1 en %d" % tag)
        end = o + ln
        if end > roff:
            fail("los datos de la etiqueta %d pisan la región" % tag)
    return values, data_off + hsize


def main():
    buf = open(sys.argv[1], "rb").read()
    if buf[:4] != b"\xed\xab\xee\xdb" or buf[4] != 3:
        fail("lead incorrecto")
    sig, off = read_header(buf, 96, 62)
    off += (8 - (off - 96) % 8) % 8 if False else 0
    pad = (8 - ((off - 96) % 8)) % 8
    off += pad
    hstart = off
    hdr, hend = read_header(buf, off, 63)
    header = buf[hstart:hend]
    payload = buf[hend:]
    if sig[1000][0] != len(header) + len(payload): fail("SIZE de firma incorrecto")
    if sig[273] != hashlib.sha256(header).hexdigest(): fail("SHA256 de cabecera incorrecto")
    if sig[269] != hashlib.sha1(header).hexdigest(): fail("SHA1 de cabecera incorrecto")
    if sig[1004] != hashlib.md5(header + payload).digest(): fail("MD5 incorrecto")
    if hdr[5092][0] != hashlib.sha256(payload).hexdigest(): fail("resumen de carga incorrecto")
    raw = gzip.decompress(payload)
    if sig[1007][0] != len(raw): fail("PAYLOADSIZE incorrecto")
    # cpio
    p, found = 0, {}
    while True:
        h = raw[p:p + 110]
        if h[:6] != b"070701": fail("cabecera cpio incorrecta en %d" % p)
        f = [int(h[6 + 8 * i: 14 + 8 * i], 16) for i in range(13)]
        namesize, filesize, mode = f[11], f[6], f[1]
        name = raw[p + 110:p + 110 + namesize - 1].decode()
        p += 110 + namesize; p += (4 - p % 4) % 4
        content = raw[p:p + filesize]; p += filesize; p += (4 - p % 4) % 4
        if name == "TRAILER!!!": break
        found[name] = (mode, content)
    paths = ["." + hdr[1118][d] + b for d, b in zip(hdr[1116], hdr[1117])]
    if sorted(paths) != sorted(found): fail("la lista de archivos no coincide con la carga")
    for i, pth in enumerate(paths):
        mode, content = found[pth]
        if hdr[1028][i] != len(content): fail("tamaño distinto: " + pth)
        if hdr[1035][i] != hashlib.sha256(content).hexdigest(): fail("resumen distinto: " + pth)
        if hdr[1030][i] != mode: fail("modo distinto: " + pth)
    print("OK  %s-%s-%s.%s  ·  %d archivos  ·  %.1f MB instalados" % (hdr[1000], hdr[1001], hdr[1002], hdr[1022], len(paths), hdr[1009][0] / 1e6))
    print("    Requiere:", ", ".join(n for n in hdr[1049] if not n.startswith("rpmlib")))
    if 5046 in hdr: print("    Recomienda:", ", ".join(hdr[5046]))


if __name__ == "__main__":
    main()
