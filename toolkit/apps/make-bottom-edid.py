#!/usr/bin/env python3
"""Generate the 128-byte DP-1 EDID override named "Bottom Screen".

Replaces the Acer Netxus GH7005 PnP ID (05 d8 -> 00 00) and 13-byte Monitor
Name descriptor (bytes 0x71..0x7d) while preserving all panel timings and flags
from a captured 128-byte hardware EDID, then recomputes the EDID checksum.
"""
import argparse
import pathlib
import sys


def patch_edid(raw: bytes) -> bytes:
    if len(raw) != 128:
        raise ValueError(f"Expected 128-byte base EDID, got {len(raw)} bytes")
    if raw[0x6C:0x71] != b"\x00\x00\x00\xfc\x00":
        raise ValueError(f"Unexpected monitor-name descriptor header: {raw[0x6C:0x71]!r}")
    edid = bytearray(raw)
    edid[0x08:0x0A] = b"\x00\x00"
    edid[0x71:0x7E] = b"Bottom Screen"
    edid[0x7F] = (256 - (sum(edid[:127]) % 256)) % 256
    assert sum(edid) % 256 == 0
    return bytes(edid)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input_edid", type=pathlib.Path, help="Path to raw 128-byte DP-1 EDID")
    ap.add_argument("output_edid", type=pathlib.Path, help="Output path (e.g. /lib/firmware/edid/bottom-screen.bin)")
    args = ap.parse_args()
    out = patch_edid(args.input_edid.read_bytes())
    args.output_edid.parent.mkdir(parents=True, exist_ok=True)
    args.output_edid.write_bytes(out)
    print(f"Wrote {len(out)} bytes -> {args.output_edid}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
