#!/usr/bin/env python3
"""
toolkit/kernel/gen-kernel-autofdo.py

Convert non-LBR ARMv8.0-A PMU (`armv8_pmuv3`) kernel cycle samples
(`perf script -F ip,sym` or `ip,sym,symoff`) + a Stage-1 `-gmlt`
`CONFIG_AUTOFDO_CLANG=y` `vmlinux` into an LLVM SampleFDO profile
(`.afdo` text + `.extbinary.afdo` binary via `llvm-profdata merge --sample`).

Automatically de-randomizes ARM64 KASLR slide by matching runtime `(ip, sym)`
pairs against `vmlinux` symbol ranges (or accepts explicit `--kaslr-slide HEX`).

Usage:
  python3 toolkit/kernel/gen-kernel-autofdo.py \
      --vmlinux /root/duo-build/kernel-a73/build-p2-o2/vmlinux \
      --perf-script /root/duo-build/soc-bus-audit/k1_perf.script \
      --out /root/duo-build/kernel-a73/k1-live.afdo
"""
import argparse
import collections
import json
import re
import subprocess
import sys


def load_vmlinux_symbols(vmlinux: str):
    """Return ({name: (addr, size)}, [(addr, size, name)]) for text symbols."""
    r = subprocess.run(
        ["llvm-nm", "--defined-only", "--print-size", "-n", vmlinux],
        capture_output=True, text=True, check=True,
    )
    by_name = {}
    all_syms = []
    for ln in r.stdout.splitlines():
        parts = ln.split()
        if len(parts) == 4 and parts[2] in ("t", "T"):
            addr = int(parts[0], 16)
            size = int(parts[1], 16)
            name = parts[3]
            if name not in by_name or size > by_name[name][1]:
                by_name[name] = (addr, size)
            base = name.split(".llvm.")[0]
            if base not in by_name:
                by_name[base] = (addr, size)
            all_syms.append((addr, size, name))
    return by_name, all_syms


def parse_perf_script(path: str):
    """Parse `perf script -F ip,sym` lines into ([(ip, sym)], {ip: count})."""
    counts: collections.Counter = collections.Counter()
    ip_sym = {}
    line_re = re.compile(r"^\s*([0-9a-fA-F]{8,16})\s+(\S+)")
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            m = line_re.match(line)
            if not m:
                continue
            addr = int(m.group(1), 16)
            sym = m.group(2).split("+")[0]
            if addr >= 0xFFFF000000000000:
                counts[addr] += 1
                if sym and sym != "[unknown]" and addr not in ip_sym:
                    ip_sym[addr] = sym
    return counts, ip_sym


def detect_kaslr_slide(ip_sym: dict, by_name: dict) -> int:
    """Detect exact ARM64 KASLR slide (multiple of 64 KiB) via symbol alignment."""
    # First check if slide == 0 already matches majority
    zero_hits = 0
    cand_slides: collections.Counter = collections.Counter()
    for ip, sym in ip_sym.items():
        if sym not in by_name:
            continue
        vaddr, vsize = by_name[sym]
        if vaddr <= ip < vaddr + max(vsize, 4):
            zero_hits += 1
        # ARM64 KASLR slide is a multiple of 64 KiB (0x10000) or 2 MiB (0x200000);
        # ip = vaddr + slide + offset, where 0 <= offset < vsize.
        # For small functions (vsize <= 4096), (ip - vaddr) rounded down to 64 KiB gives slide.
        if 4 <= vsize <= 2048:
            diff = ip - vaddr
            for grain in (0x10000, 0x1000):
                s = diff & ~(grain - 1)
                if 0 <= (ip - s) - vaddr < vsize:
                    cand_slides[s] += 1
                    break

    if not cand_slides:
        return 0
    best_slide, best_votes = cand_slides.most_common(1)[0]
    if zero_hits >= best_votes:
        return 0

    # Verify exact slide: count total matched samples within [vaddr, vaddr+vsize)
    matched = 0
    total = 0
    for ip, sym in ip_sym.items():
        if sym not in by_name:
            continue
        total += 1
        vaddr, vsize = by_name[sym]
        if vaddr <= (ip - best_slide) < vaddr + max(vsize, 4):
            matched += 1
    print(f"Auto-detected KASLR slide: 0x{best_slide:x} (verified {matched}/{total} unique named kernel IPs)")
    return best_slide


def get_function_start_lines(vmlinux: str, funcs: set, by_name: dict) -> dict:
    """Resolve DWARF declaration line of each function via llvm-symbolizer."""
    names = [n for n in funcs if n in by_name]
    if not names:
        return {}
    addrs = [f"0x{by_name[n][0]:x}" for n in names]
    proc = subprocess.run(
        ["llvm-symbolizer", "--obj", vmlinux, "--output-style=JSON", "--no-inlines"],
        input="\n".join(addrs) + "\n",
        capture_output=True, text=True, check=True,
    )
    start_lines = {}
    for name, out_ln in zip(names, proc.stdout.splitlines()):
        try:
            obj = json.loads(out_ln)
            sym = obj.get("Symbol", [{}])[0]
            line = int(sym.get("Line", 0))
            if line > 0:
                start_lines[name] = line
        except Exception:
            continue
    return start_lines


def symbolize_ips(vmlinux: str, ip_counts: collections.Counter, slide: int, by_name: dict) -> dict:
    """Symbolize unique de-randomized kernel IPs into per-function line/discriminator maps."""
    vaddrs = []
    counts_list = []
    for ip, cnt in ip_counts.items():
        va = ip - slide
        if va > 0:
            vaddrs.append(va)
            counts_list.append(cnt)
    if not vaddrs:
        return {}

    proc = subprocess.run(
        ["llvm-symbolizer", "--obj", vmlinux, "--output-style=JSON", "--inlines"],
        input="\n".join(f"0x{va:x}" for va in vaddrs) + "\n",
        capture_output=True, text=True, check=True,
    )
    raw_hits = []
    funcs = set()
    for cnt, out_ln in zip(counts_list, proc.stdout.splitlines()):
        try:
            obj = json.loads(out_ln)
            syms = obj.get("Symbol", [])
            if not syms:
                continue
            top = syms[-1]
            fn = top.get("FunctionName", "")
            line = int(top.get("Line", 0))
            disc = int(top.get("Discriminator", 0))
            if not fn or fn == "??" or line <= 0:
                continue
            base_fn = fn.split(".llvm.")[0]
            funcs.add(fn)
            funcs.add(base_fn)
            raw_hits.append((fn, base_fn, line, disc, cnt))
        except Exception:
            continue

    start_lines = get_function_start_lines(vmlinux, funcs, by_name)

    profile: dict = collections.defaultdict(lambda: collections.Counter())
    for fn, base_fn, line, disc, cnt in raw_hits:
        start = start_lines.get(fn) or start_lines.get(base_fn) or 0
        if start <= 0 or line < start:
            continue
        offset = line - start
        profile[base_fn][(offset, disc)] += cnt
    return profile


def write_afdo(profile: dict, out_path: str, min_func_samples: int = 2):
    """Write LLVM text SampleFDO profile and convert to extbinary via llvm-profdata."""
    text_path = out_path + ".txt"
    kept_funcs = 0
    total_samples = 0
    with open(text_path, "w", encoding="utf-8") as f:
        for fn, loc_counts in sorted(profile.items(), key=lambda kv: -sum(kv[1].values())):
            fn_total = sum(loc_counts.values())
            if fn_total < min_func_samples:
                continue
            head = max(1, loc_counts.get((0, 0), fn_total // 4))
            f.write(f"{fn}:{fn_total}:{head}\n")
            for (off, disc), cnt in sorted(loc_counts.items()):
                if disc > 0:
                    f.write(f" {off}.{disc}: {cnt}\n")
                else:
                    f.write(f" {off}: {cnt}\n")
            kept_funcs += 1
            total_samples += fn_total

    subprocess.run(
        ["llvm-profdata", "merge", "--sample", "--extbinary", text_path, "-o", out_path],
        check=True,
    )
    return kept_funcs, total_samples, text_path


def main() -> int:
    ap = argparse.ArgumentParser(description="Generate LLVM SampleFDO .afdo from armv8_pmuv3 perf script")
    ap.add_argument("--vmlinux", required=True, help="Stage-1 CONFIG_AUTOFDO_CLANG=y vmlinux with -gmlt")
    ap.add_argument("--perf-script", required=True, help="Output of `perf script -F ip,sym`")
    ap.add_argument("--out", required=True, help="Output .afdo (extbinary) path")
    ap.add_argument("--kaslr-slide", default="auto", help="Hex KASLR slide or 'auto' (default: auto)")
    ap.add_argument("--min-samples", type=int, default=2, help="Min samples per function (default: 2)")
    args = ap.parse_args()

    by_name, _ = load_vmlinux_symbols(args.vmlinux)
    ip_counts, ip_sym = parse_perf_script(args.perf_script)
    if not ip_counts:
        print("ERROR: No kernel IP samples parsed from", args.perf_script, file=sys.stderr)
        return 1
    print(f"Parsed {sum(ip_counts.values())} kernel samples across {len(ip_counts)} unique IPs")

    if args.kaslr_slide == "auto":
        slide = detect_kaslr_slide(ip_sym, by_name)
    else:
        slide = int(args.kaslr_slide, 16)
        print(f"Using explicit KASLR slide: 0x{slide:x}")

    profile = symbolize_ips(args.vmlinux, ip_counts, slide, by_name)
    kept, total, txt_path = write_afdo(profile, args.out, args.min_samples)
    print(f"Wrote LLVM AutoFDO profile: {args.out} ({kept} functions, {total} samples; text: {txt_path})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
