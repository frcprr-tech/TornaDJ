#!/usr/bin/env python3
"""
Genera un paquete RPM (formato v4, el de Fedora/openSUSE/RHEL) a partir de una carpeta raíz ya
preparada, sin necesitar rpmbuild. Escribe: lead, cabecera de firma (tamaños, MD5, SHA1, SHA256),
cabecera principal (metadatos, lista de archivos, dependencias, scripts) y carga cpio "newc" en gzip.

Uso: make-rpm.py --root DIR --out archivo.rpm --name tornadj --version 2.0.0 [--release 1] ...
"""
import argparse, gzip, hashlib, io, os, stat, struct, time

# tipos de dato de la cabecera RPM
NULL, CHAR, INT8, INT16, INT32, INT64, STRING, BIN, STRING_ARRAY, I18NSTRING = range(10)
ALIGN = {INT16: 2, INT32: 4, INT64: 8}

RPMSENSE_LESS, RPMSENSE_GREATER, RPMSENSE_EQUAL = 0x02, 0x04, 0x08
RPMSENSE_INTERP, RPMSENSE_SCRIPT_POST, RPMSENSE_SCRIPT_POSTUN = 0x100, 0x400, 0x1000
RPMSENSE_RPMLIB = 0x1000000
RPMFILE_DOC, RPMFILE_LICENSE = 1 << 1, 1 << 7


class Header:
    def __init__(self, region_tag):
        self.region = region_tag
        self.entries = {}

    def add(self, tag, typ, value):
        self.entries[tag] = (typ, value)

    @staticmethod
    def _encode(typ, value):
        if typ == STRING:
            return value.encode() + b"\0", 1
        if typ in (STRING_ARRAY, I18NSTRING):
            return b"".join(v.encode() + b"\0" for v in value), len(value)
        if typ == BIN:
            return bytes(value), len(value)
        fmt = {CHAR: "B", INT8: "B", INT16: "H", INT32: "I", INT64: "Q"}[typ]
        return struct.pack(">%d%s" % (len(value), fmt), *value), len(value)

    def to_bytes(self):
        index, data = [], bytearray()
        for tag in sorted(self.entries):
            typ, value = self.entries[tag]
            blob, count = self._encode(typ, value)
            a = ALIGN.get(typ, 1)
            while len(data) % a:
                data += b"\0"
            index.append(struct.pack(">iiii", tag, typ, len(data), count))
            data += blob
        n = len(index) + 1                                     # + la entrada de región
        trailer = struct.pack(">iiii", self.region, BIN, -16 * n, 16)
        region_entry = struct.pack(">iiii", self.region, BIN, len(data), 16)
        data += trailer
        return (b"\x8e\xad\xe8\x01\0\0\0\0" + struct.pack(">ii", n, len(data))
                + region_entry + b"".join(index) + bytes(data))


def cpio_newc(entries):
    """entries: lista de (ruta './usr/...', modo, mtime, contenido, inodo)."""
    out = io.BytesIO()
    def write(name, mode, mtime, content, ino, nlink=1):
        nm = name.encode() + b"\0"
        hdr = "070701" + "".join("%08x" % v for v in (ino, mode, 0, 0, nlink, mtime, len(content), 0, 0, 0, 0, len(nm), 0))
        out.write(hdr.encode() + nm)
        out.write(b"\0" * ((4 - (110 + len(nm)) % 4) % 4))
        out.write(content)
        out.write(b"\0" * ((4 - len(content) % 4) % 4))
    for e in entries:
        write(*e)
    write("TRAILER!!!", 0, 0, b"", 0, nlink=1)
    return out.getvalue()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--release", default="1")
    ap.add_argument("--arch", default="x86_64")
    ap.add_argument("--summary", default="")
    ap.add_argument("--description", default="")
    ap.add_argument("--license", default="AGPL-3.0-or-later")
    ap.add_argument("--group", default="Applications/Multimedia")
    ap.add_argument("--url", default="")
    ap.add_argument("--requires", action="append", default=[])
    ap.add_argument("--recommends", action="append", default=[])
    ap.add_argument("--postin", default="")
    ap.add_argument("--postun", default="")
    a = ap.parse_args()

    mtime = int(os.environ.get("SOURCE_DATE_EPOCH", time.time()))
    files = []
    for dirpath, dirnames, filenames in os.walk(a.root):
        dirnames.sort()
        for fn in sorted(filenames):
            full = os.path.join(dirpath, fn)
            rel = "/" + os.path.relpath(full, a.root)
            files.append((rel, full))
    files.sort()

    basenames, dirnames_list, dirindexes = [], [], []
    sizes, modes, mtimes, digests, flags, inodes = [], [], [], [], [], []
    cpio_entries, total = [], 0
    for i, (rel, full) in enumerate(files, start=1):
        content = open(full, "rb").read()
        mode = stat.S_IFREG | (0o755 if os.access(full, os.X_OK) else 0o644)
        d, b = os.path.dirname(rel) + "/", os.path.basename(rel)
        if d not in dirnames_list:
            dirnames_list.append(d)
        dirindexes.append(dirnames_list.index(d))
        basenames.append(b)
        sizes.append(len(content)); modes.append(mode); mtimes.append(mtime)
        digests.append(hashlib.sha256(content).hexdigest())
        flags.append(RPMFILE_LICENSE if b.upper().startswith("LICENSE") else (RPMFILE_DOC if "/doc/" in rel else 0))
        inodes.append(i)
        cpio_entries.append(("." + rel, mode, mtime, content, i))
        total += len(content)
    nf = len(files)

    payload_raw = cpio_newc(cpio_entries)
    payload = gzip.compress(payload_raw, compresslevel=9, mtime=0)

    # dependencias: las de rpmlib que exige este formato + las indicadas
    req = [("rpmlib(CompressedFileNames)", "3.0.4-1", RPMSENSE_RPMLIB | RPMSENSE_LESS | RPMSENSE_EQUAL),
           ("rpmlib(FileDigests)", "4.6.0-1", RPMSENSE_RPMLIB | RPMSENSE_LESS | RPMSENSE_EQUAL),
           ("rpmlib(PayloadFilesHavePrefix)", "4.0-1", RPMSENSE_RPMLIB | RPMSENSE_LESS | RPMSENSE_EQUAL)]
    if a.postin or a.postun:
        req.append(("/bin/sh", "", RPMSENSE_INTERP | RPMSENSE_SCRIPT_POST | RPMSENSE_SCRIPT_POSTUN))
    req += [(r, "", 0) for r in a.requires]
    req.sort(key=lambda x: x[0])

    evr = "%s-%s" % (a.version, a.release)
    h = Header(63)                                    # RPMTAG_HEADERIMMUTABLE
    h.add(100, STRING_ARRAY, ["C"])                   # HEADERI18NTABLE
    h.add(1000, STRING, a.name)
    h.add(1001, STRING, a.version)
    h.add(1002, STRING, a.release)
    h.add(1004, I18NSTRING, [a.summary])
    h.add(1005, I18NSTRING, [a.description])
    h.add(1006, INT32, [mtime])                       # BUILDTIME
    h.add(1007, STRING, "tornadj-build")              # BUILDHOST
    h.add(1009, INT32, [total])                       # SIZE
    h.add(1014, STRING, a.license)
    h.add(1016, I18NSTRING, [a.group])
    if a.url:
        h.add(1020, STRING, a.url)
    h.add(1021, STRING, "linux")
    h.add(1022, STRING, a.arch)
    if a.postin:
        h.add(1023, STRING, a.postin); h.add(1085, STRING, "/bin/sh")
    if a.postun:
        h.add(1024, STRING, a.postun); h.add(1086, STRING, "/bin/sh")
    h.add(1028, INT32, sizes)
    h.add(1030, INT16, modes)
    h.add(1033, INT16, [0] * nf)                      # FILERDEVS
    h.add(1034, INT32, mtimes)
    h.add(1035, STRING_ARRAY, digests)
    h.add(1036, STRING_ARRAY, [""] * nf)              # FILELINKTOS
    h.add(1037, INT32, flags)
    h.add(1039, STRING_ARRAY, ["root"] * nf)
    h.add(1040, STRING_ARRAY, ["root"] * nf)
    h.add(1044, STRING, "%s-%s.src.rpm" % (a.name, evr))
    h.add(1047, STRING_ARRAY, [a.name, "%s(x86-64)" % a.name])
    h.add(1048, INT32, [f for _, _, f in req])
    h.add(1049, STRING_ARRAY, [n for n, _, _ in req])
    h.add(1050, STRING_ARRAY, [v for _, v, _ in req])
    h.add(1064, STRING, "4.19.1")                     # RPMVERSION
    h.add(1095, INT32, [1] * nf)                      # FILEDEVICES
    h.add(1096, INT32, inodes)
    h.add(1097, STRING_ARRAY, [""] * nf)              # FILELANGS
    h.add(1112, INT32, [RPMSENSE_EQUAL, RPMSENSE_EQUAL])
    h.add(1113, STRING_ARRAY, [evr, evr])
    h.add(1116, INT32, dirindexes)
    h.add(1117, STRING_ARRAY, basenames)
    h.add(1118, STRING_ARRAY, dirnames_list)
    h.add(1124, STRING, "cpio")
    h.add(1125, STRING, "gzip")
    h.add(1126, STRING, "9")
    h.add(1132, STRING, "%s-redhat-linux-gnu" % a.arch)
    h.add(5011, INT32, [8])                           # FILEDIGESTALGO = SHA256
    if a.recommends:
        h.add(5046, STRING_ARRAY, a.recommends)
        h.add(5047, STRING_ARRAY, [""] * len(a.recommends))
        h.add(5048, INT32, [0] * len(a.recommends))
    h.add(5092, STRING_ARRAY, [hashlib.sha256(payload).hexdigest()])   # PAYLOADDIGEST
    h.add(5093, INT32, [8])                                            # PAYLOADDIGESTALGO
    h.add(5097, STRING_ARRAY, [hashlib.sha256(payload_raw).hexdigest()])  # PAYLOADDIGESTALT
    header = h.to_bytes()

    sig = Header(62)                                  # RPMTAG_HEADERSIGNATURES
    sig.add(269, STRING, hashlib.sha1(header).hexdigest())             # SHA1
    sig.add(273, STRING, hashlib.sha256(header).hexdigest())           # SHA256
    sig.add(1000, INT32, [len(header) + len(payload)])                 # SIZE
    sig.add(1004, BIN, hashlib.md5(header + payload).digest())         # MD5
    sig.add(1007, INT32, [len(payload_raw)])                           # PAYLOADSIZE
    sigb = sig.to_bytes()
    sigb += b"\0" * ((8 - len(sigb) % 8) % 8)

    name = ("%s-%s" % (a.name, evr)).encode()[:65]
    lead = struct.pack(">4sBBhh66shh16s", b"\xed\xab\xee\xdb", 3, 0, 0, 1, name, 1, 5, b"\0" * 16)
    with open(a.out, "wb") as f:
        f.write(lead + sigb + header + payload)
    print("Creado:", a.out)


if __name__ == "__main__":
    main()
