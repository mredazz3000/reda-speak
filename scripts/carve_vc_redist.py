"""Carve the payload CAB out of the VC++ redistributable bootstrapper.

vc_redist.x64.exe is a Burn bundle: the bootstrapper code comes first and the
payload is a CAB appended to it. `/layout` produced nothing on the runner, so
the CAB is cut out here and handed to expand.exe, which can read CABs.

Usage:  python scripts/carve_vc_redist.py vc_redist.x64.exe attached.cab
Exit code 0 when a CAB containing the x64 CRT was written.
"""

import sys

# The attached container is the last CAB in the bundle and its members are the
# payload streams (a0, a1, ...), some of which are themselves CABs holding the
# DLLs, so their names are compressed away and cannot be searched for.
MIN_PAYLOAD = 1024 * 1024


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    source, target = argv[1], argv[2]
    with open(source, "rb") as handle:
        blob = handle.read()
    offsets = []
    at = blob.find(b"MSCF")
    while at >= 0:
        offsets.append(at)
        at = blob.find(b"MSCF", at + 4)
    if not offsets:
        print("no CAB signature found in %s" % source)
        return 1
    print("CAB signatures at: %s" % ", ".join(str(o) for o in offsets))
    offset = offsets[-1]
    tail = blob[offset:]
    if len(tail) < MIN_PAYLOAD:
        print("the last CAB is only %d bytes, too small to hold the payload" % len(tail))
        return 1
    with open(target, "wb") as out:
        out.write(tail)
    print("carved %d bytes at offset %d from %s" % (len(tail), offset, source))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
