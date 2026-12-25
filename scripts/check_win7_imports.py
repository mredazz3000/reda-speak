"""Fail the build if any shipped binary imports a Windows 8+ entry point.

A binary that imports one of these functions will not load on Windows 7 at all:
the loader resolves every import before the program runs. That is how v1.1.1
shipped something that could not start on the machine it was built for.

Usage:  python scripts/check_win7_imports.py dist [more paths...]
Each path may be a file or a directory (scanned for *.exe and *.dll).
Exit code 0 when everything is clean, 1 when something is not.
"""

import os
import struct
import sys

# Entry points that do not exist on Windows 7. KERNEL32 for the first three,
# the synchronisation API set for WaitOnAddress, KERNEL32 for SetThreadDescription.
FORBIDDEN = {
    "CreateFile2",                      # Windows 8
    "CopyFile2",                        # Windows 8
    "GetSystemTimePreciseAsFileTime",   # Windows 8
    "WaitOnAddress",                    # Windows 8
    "SetThreadDescription",             # Windows 10 1607
}


def _u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def _u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def _u64(b, o):
    return struct.unpack_from("<Q", b, o)[0]


def read_imports(path):
    """Return (imports, delay_imports, is64): both dicts map dll name -> names."""
    with open(path, "rb") as handle:
        b = handle.read()
    if b[:2] != b"MZ":
        raise ValueError("not an MZ executable")
    pe = _u32(b, 0x3C)
    if b[pe:pe + 4] != b"PE\0\0":
        raise ValueError("no PE signature")
    coff = pe + 4
    nsections = _u16(b, coff + 2)
    opt_size = _u16(b, coff + 16)
    opt = coff + 20
    magic = _u16(b, opt)
    if magic == 0x20B:
        is64 = True
    elif magic == 0x10B:
        is64 = False
    else:
        raise ValueError("unknown optional header magic 0x%x" % magic)
    dirs_at = opt + (112 if is64 else 96)
    ndirs = _u32(b, dirs_at - 4)
    dirs = [(_u32(b, dirs_at + i * 8), _u32(b, dirs_at + i * 8 + 4))
            for i in range(ndirs)]
    sections = []
    sec_at = opt + opt_size
    for i in range(nsections):
        s = sec_at + i * 40
        vsize = _u32(b, s + 8)
        vaddr = _u32(b, s + 12)
        rawsize = _u32(b, s + 16)
        rawptr = _u32(b, s + 20)
        sections.append((vaddr, max(vsize, rawsize), rawptr))

    def to_offset(rva):
        for vaddr, span, rawptr in sections:
            if vaddr <= rva < vaddr + span:
                return rawptr + (rva - vaddr)
        return None

    def read_cstr(rva):
        off = to_offset(rva)
        if off is None:
            return None
        end = b.index(b"\0", off)
        return b[off:end].decode("latin1")

    def read_thunks(rva, wide):
        out = []
        off = to_offset(rva)
        if off is None:
            return out
        step = 8 if wide else 4
        while True:
            value = _u64(b, off) if wide else _u32(b, off)
            if value == 0:
                break
            by_ordinal = (value >> 63) if wide else (value >> 31)
            if by_ordinal:
                out.append("#%d" % (value & 0xFFFF))
            else:
                out.append(read_cstr((value & 0x7FFFFFFF) + 2) or "?")
            off += step
        return out

    imports = {}
    if len(dirs) > 1 and dirs[1][0]:
        base = to_offset(dirs[1][0])
        i = 0
        while True:
            desc = b[base + i * 20: base + i * 20 + 20]
            if len(desc) < 20:
                break
            ilt, _ts, _fc, name, iat = struct.unpack("<IIIII", desc)
            if name == 0:
                break
            imports[read_cstr(name)] = read_thunks(ilt or iat, is64)
            i += 1
    delay = {}
    if len(dirs) > 13 and dirs[13][0]:
        base = to_offset(dirs[13][0])
        i = 0
        while True:
            desc = b[base + i * 32: base + i * 32 + 32]
            if len(desc) < 32:
                break
            _attrs, name, _mod, iat, intable, _biat, _uiat, _ts = struct.unpack(
                "<IIIIIIII", desc)
            if name == 0:
                break
            delay[read_cstr(name)] = read_thunks(intable or iat, is64)
            i += 1
    return imports, delay, is64


def targets(paths):
    for path in paths:
        if os.path.isdir(path):
            for root, _dirs, files in os.walk(path):
                for name in sorted(files):
                    if name.lower().endswith((".exe", ".dll")):
                        yield os.path.join(root, name)
        else:
            yield path


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    bad = 0
    checked = 0
    for path in targets(argv[1:]):
        checked += 1
        name = os.path.basename(path)
        try:
            imports, delay, is64 = read_imports(path)
        except Exception as error:  # noqa: BLE001 - report and fail the gate
            print("%-40s UNREADABLE (%s)" % (name, error))
            bad += 1
            continue
        hits = []
        for dll, funcs in imports.items():
            hits += ["%s!%s" % (dll, f) for f in funcs if f in FORBIDDEN]
        for dll, funcs in delay.items():
            hits += ["%s!%s (delay)" % (dll, f) for f in funcs if f in FORBIDDEN]
        arch = "x64" if is64 else "x86"
        if hits:
            bad += 1
            print("%-40s %s FAIL %s" % (name, arch, ", ".join(sorted(hits))))
        else:
            print("%-40s %s ok" % (name, arch))
    print("")
    if bad:
        print("GATE FAILED: %d of %d binaries import a Windows 8+ entry point "
              "and cannot load on Windows 7." % (bad, checked))
        return 1
    print("GATE PASSED: %d binaries, no Windows 8+ entry points." % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
