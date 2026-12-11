#!/usr/bin/env python3
"""
/usr/local/libexec/duosteam-unity-evmd.py

Reusable, SHA-256-cached PE analyzer for Unity x86 (PE32) and x86_64 (PE32+)
Windows games on DuoLinux (SM6125 Cortex-A73 ARMv8.0-A + FEX-2612 ARM64EC/WOW64).

Why:
  Most Unity Windows builds ship without PE VolatileMetadata, forcing FEX-2612
  to emit full ARMv8.0 TSO barriers (`ldar` / `stlr`) on every memory access
  (~30-50% CPU penalty). Only Unity's lock-free multithreaded SPSC/MPMC ring
  buffers (GfxDeviceWorker + JobQueue) actually require strict TSO ordering;
  the remaining ~90-97% of UnityPlayer.dll (or monolithic Unity <Game>.exe) +
  GameAssembly.dll is single-threaded or guarded by explicit `lock` atomics /
  OS synchronization.

What this tool does:
  1. Locates UnityPlayer.dll (Unity 2018.2+) or monolithic <Game>.exe paired
     with <Game>_Data/ (Unity 4/5/2017/2018.1) in <game_workdir>.
  2. Checks PE32/PE32+ LoadConfig directory: if native VolatileMetadataPointer
     != 0, prints nothing (FEX already uses it).
  3. Otherwise locates xrefs in `.text` (RIP-relative LEA on x86_64; direct
     32-bit VA immediates on x86) to Unity's canonical threaded worker strings
     (`UnityGfxDeviceWorker` / `GfxDeviceWorker` and `JobSystem: Creating
     JobQueue` / `JobQueue`), carves conservative TSO=1 guard bands around
     those clusters, and emits a FEX_EXTENDEDVOLATILEMETADATA specification
     covering all remaining `.text` ranges plus GameAssembly.dll (if present)
     and version.dll (if Unity opt shim is used).
  4. Caches the result by (v2 + size + mtime + first/last 64KB hash) in
     `$XDG_CACHE_HOME/duosteam/unity-evmd/` for <5 ms repeat launches.
"""

import hashlib
import json
import os
import re
import struct
import sys

LEA_RIP_RE = re.compile(rb"[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]")

# Required anchor groups: (string_candidates, guard_before_bytes, guard_after_bytes)
TSO_ANCHORS = [
    ([b"UnityGfxDeviceWorker", b"GfxDeviceWorker"], 0x30000, 0x20000),
    ([b"JobSystem: Creating JobQueue", b"JobSystem: Creating JobQueue using", b"JobQueue", b"Worker Thread"], 0x20000, 0x18000),
]

# Optional lock-free subsystem anchors (guarded whenever present, without failing if absent)
OPTIONAL_TSO_ANCHORS = [
    ([b"AsyncReadManager"], 0x18000, 0x10000),
    ([b"EnlightenWorker"], 0x10000, 0x10000),
    ([b"BatchDeleteObjects"], 0x10000, 0x10000),
]


def parse_pe(data: bytes):
    if len(data) < 0x100 or data[:2] != b"MZ":
        return None
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_off + 0x108 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        return None
    machine, n_sec = struct.unpack_from("<HH", data, pe_off + 4)
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]

    if machine == 0x8664 and magic == 0x20B:  # PE32+ AMD64
        bits = 64
        image_base = struct.unpack_from("<Q", data, opt_off + 24)[0]
        num_rva = struct.unpack_from("<I", data, opt_off + 108)[0]
        dd_off = opt_off + 112
    elif machine == 0x014C and magic == 0x10B:  # PE32 i386
        bits = 32
        image_base = struct.unpack_from("<I", data, opt_off + 28)[0]
        num_rva = struct.unpack_from("<I", data, opt_off + 92)[0]
        dd_off = opt_off + 96
    else:
        return None

    # DataDirectory[10] = IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG
    load_cfg_rva = load_cfg_sz = 0
    if num_rva > 10:
        load_cfg_rva, load_cfg_sz = struct.unpack_from("<II", data, dd_off + 10 * 8)

    sec_off = opt_off + opt_sz
    secs = []
    for i in range(n_sec):
        o = sec_off + i * 40
        if o + 40 > len(data):
            break
        name = data[o : o + 8].rstrip(b"\x00").decode("latin1", errors="ignore")
        vsz, vaddr, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
        secs.append((name, vaddr, vsz, rptr, rsz))

    return {
        "bits": bits,
        "image_base": image_base,
        "secs": secs,
        "load_cfg_rva": load_cfg_rva,
        "load_cfg_sz": load_cfg_sz,
    }


def rva_to_off(secs, rva):
    for _, va, vsz, rp, rsz in secs:
        if va <= rva < va + max(vsz, rsz):
            off = rp + (rva - va)
            return off if off < rp + rsz else None
    return None


def off_to_rva(secs, off):
    for _, va, vsz, rp, rsz in secs:
        if rp <= off < rp + rsz:
            return va + (off - rp)
    return None


def has_native_volatile_metadata(data: bytes, pe: dict) -> bool:
    rva = pe["load_cfg_rva"]
    if not rva:
        return False
    off = rva_to_off(pe["secs"], rva)
    if off is None:
        return False
    if pe["bits"] == 64:
        if off + 0x100 > len(data):
            return False
        cfg_size = struct.unpack_from("<I", data, off)[0]
        # IMAGE_LOAD_CONFIG_DIRECTORY64::VolatileMetadataPointer is at offset 0xF8
        if cfg_size >= 0x100:
            return struct.unpack_from("<Q", data, off + 0xF8)[0] != 0
    else:
        if off + 0xA4 > len(data):
            return False
        cfg_size = struct.unpack_from("<I", data, off)[0]
        # IMAGE_LOAD_CONFIG_DIRECTORY32::VolatileMetadataPointer is at offset 0xA0
        if cfg_size >= 0xA4:
            return struct.unpack_from("<I", data, off + 0xA0)[0] != 0
    return False


def analyze_unity_player(up_path: str):
    data = open(up_path, "rb").read()
    pe = parse_pe(data)
    if not pe:
        return {"status": "not_pe"}
    if has_native_volatile_metadata(data, pe):
        return {"status": "native_volatile_metadata"}

    text_sec = next((s for s in pe["secs"] if s[0] == ".text"), None)
    if not text_sec:
        return {"status": "no_text_section"}
    _, text_va, text_vsz, text_rp, text_rsz = text_sec
    text_end = text_va + text_vsz
    text = data[text_rp : text_rp + text_rsz]

    # Collect target RVAs of anchor strings
    target_rvas = {}
    anchors_found_groups = 0
    for grp_idx, (cands, before, after) in enumerate(TSO_ANCHORS):
        found_grp = False
        for s in cands:
            pos = data.find(s)
            if pos >= 0:
                srva = off_to_rva(pe["secs"], pos)
                if srva is not None:
                    target_rvas[srva] = (s.decode("latin1"), before, after, grp_idx)
                    found_grp = True
                    break
        if found_grp:
            anchors_found_groups += 1

    if anchors_found_groups < 2:
        return {"status": "anchors_incomplete", "found": anchors_found_groups}

    # Add optional lock-free ring/async-loader anchors when present (grp_idx = -1 -> optional)
    for cands, before, after in OPTIONAL_TSO_ANCHORS:
        for s in cands:
            pos = data.find(s)
            if pos >= 0:
                srva = off_to_rva(pe["secs"], pos)
                if srva is not None and srva not in target_rvas:
                    target_rvas[srva] = (s.decode("latin1"), before, after, -1)
                    break

    tso1_bands = []
    anchors_hit = {}
    groups_hit = set()
    t_len = len(text)

    if pe["bits"] == 64:
        # Single fast regex pass over .text for RIP-relative LEA instructions
        for m in LEA_RIP_RE.finditer(text):
            i = m.start()
            if i + 7 > t_len:
                continue
            disp = struct.unpack_from("<i", text, i + 3)[0]
            tgt = text_va + i + 7 + disp
            info = target_rvas.get(tgt)
            if info is not None:
                label, before, after, grp_idx = info
                xref_rva = text_va + i
                lo = max(text_va, (xref_rva - before) & ~0xFFF)
                hi = min(text_end, (xref_rva + after + 0xFFF) & ~0xFFF)
                tso1_bands.append((lo, hi))
                anchors_hit.setdefault(label, []).append(hex(xref_rva))
                if grp_idx >= 0:
                    groups_hit.add(grp_idx)
    else:
        # PE32 x86: direct 32-bit VA immediates inside .text
        img_base = pe["image_base"]
        for srva, (label, before, after, grp_idx) in target_rvas.items():
            va_bytes = struct.pack("<I", (img_base + srva) & 0xFFFFFFFF)
            pos = 0
            while True:
                i = text.find(va_bytes, pos)
                if i < 0:
                    break
                pos = i + 1
                xref_rva = text_va + i
                lo = max(text_va, (xref_rva - before) & ~0xFFF)
                hi = min(text_end, (xref_rva + after + 0xFFF) & ~0xFFF)
                tso1_bands.append((lo, hi))
                anchors_hit.setdefault(label, []).append(hex(xref_rva))
                if grp_idx >= 0:
                    groups_hit.add(grp_idx)

    if len(groups_hit) < 2:
        return {"status": "xrefs_incomplete", "hits": anchors_hit}

    # Merge overlapping TSO=1 guard bands
    tso1_bands.sort()
    merged = []
    for lo, hi in tso1_bands:
        if merged and lo <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], hi))
        else:
            merged.append((lo, hi))

    # Complement inside [.text start, .text end) -> safe TSO=0 ranges
    tso0_ranges = []
    cur = text_va
    for lo, hi in merged:
        if cur < lo:
            tso0_ranges.append((cur, lo))
        cur = max(cur, hi)
    if cur < text_end:
        tso0_ranges.append((cur, text_end))

    return {
        "status": "ok",
        "bits": pe["bits"],
        "module": os.path.basename(up_path),
        "text_va": text_va,
        "text_end": text_end,
        "anchors": anchors_hit,
        "tso1_bands": [[hex(a), hex(b)] for a, b in merged],
        "tso0_ranges": [[a, b] for a, b in tso0_ranges],
    }


def quick_fingerprint(path: str) -> str:
    st = os.stat(path)
    h = hashlib.sha256()
    h.update(f"v3:{os.path.basename(path)}:{st.st_size}:{st.st_mtime_ns}:".encode())
    with open(path, "rb") as f:
        h.update(f.read(65536))
        if st.st_size > 65536:
            f.seek(max(0, st.st_size - 65536))
            h.update(f.read(65536))
    return h.hexdigest()[:24]


def main():
    if len(sys.argv) < 2:
        print("Usage: duosteam-unity-evmd.py <game_workdir> [--with-version-shim] [--json]", file=sys.stderr)
        sys.exit(2)

    wdir = sys.argv[1]
    with_ver = "--with-version-shim" in sys.argv[2:]
    want_json = "--json" in sys.argv[2:]

    up_path = None
    has_ga = False
    entries = os.listdir(wdir) if os.path.isdir(wdir) else []
    low_map = {entry.lower(): entry for entry in entries}
    for entry in entries:
        low = entry.lower()
        if low == "unityplayer.dll":
            up_path = os.path.join(wdir, entry)
        elif low == "gameassembly.dll":
            has_ga = True

    if not up_path:
        # Monolithic Unity 4/5/2017/2018.1: <Stem>.exe paired with <Stem>_Data/
        for entry in entries:
            if entry.lower().endswith("_data") and os.path.isdir(os.path.join(wdir, entry)):
                exe_low = entry[:-5].lower() + ".exe"
                if exe_low in low_map:
                    cand = os.path.join(wdir, low_map[exe_low])
                    if os.path.isfile(cand):
                        up_path = cand
                        break

    if not up_path or not os.path.isfile(up_path):
        sys.exit(0)

    cache_dir = os.path.join(
        os.environ.get("XDG_CACHE_HOME", os.path.expanduser("~/.cache")),
        "duosteam",
        "unity-evmd",
    )
    fp = quick_fingerprint(up_path)
    cache_file = os.path.join(cache_dir, f"{fp}.json")

    res = None
    if os.path.isfile(cache_file):
        try:
            res = json.load(open(cache_file, "r", encoding="utf-8"))
        except Exception:
            res = None

    if res is None:
        res = analyze_unity_player(up_path)
        try:
            os.makedirs(cache_dir, exist_ok=True)
            with open(cache_file, "w", encoding="utf-8") as f:
                json.dump(res, f)
        except Exception:
            pass

    if want_json:
        print(json.dumps(res, indent=2))
        return

    if res.get("status") != "ok":
        return

    parts = []
    if with_ver:
        parts.extend(["version.dll", "VERSION.DLL"])
    if has_ga:
        parts.extend(["gameassembly.dll", "GameAssembly.dll"])
    mod = res.get("module") or os.path.basename(up_path)
    rng_str = ",".join(f"{a:x}-{b:x}" for a, b in res["tso0_ranges"])
    parts.append(f"{mod.lower()};{rng_str}")
    if mod != mod.lower():
        parts.append(f"{mod};{rng_str}")
    print(":".join(parts))


if __name__ == "__main__":
    main()
