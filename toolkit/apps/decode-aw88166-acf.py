#!/usr/bin/env python3
"""Decode Awinic aw88166_acf.bin firmware/profile containers.

Derived strictly from Linux kernel sources:
  - sound/soc/codecs/aw88395/aw88395_data_type.h (aw_cfg_hdr, aw_cfg_dde*, aw_sec_type)
  - sound/soc/codecs/aw88395/aw88395_lib.h (HEADER_LEN=60, DATA_TYPE_*, offsets)
  - sound/soc/codecs/aw88395/aw88395_lib.c (32-bit byte checksum & bin parser)
  - sound/soc/codecs/aw88166.h (AW88166 register map, DSPBY bit 2, VOL bits 0..9)

No third-party dependencies.
"""

from __future__ import annotations

import argparse
import pathlib
import struct
import sys
from typing import Any


ACF_FILE_ID = 0x0A15F908
CFG_HDR_FMT = "<I24s16s4s8I"  # sizeof(struct aw_cfg_hdr) = 76
CFG_DDE_V0_FMT = "<I16sHHHH4I5I"  # sizeof(struct aw_cfg_dde) = 64
CFG_DDE_V1_FMT = "<I16sHHHH4I32sI4I"  # sizeof(struct aw_cfg_dde_v1) = 96

CFG_HDR_VER_V0 = 0x00000001
CFG_HDR_VER_V1 = 0x01000000

ACF_SEC_TYPES = {
    0: "ACF_SEC_TYPE_REG",
    1: "ACF_SEC_TYPE_DSP",
    2: "ACF_SEC_TYPE_DSP_CFG",
    3: "ACF_SEC_TYPE_DSP_FW",
    4: "ACF_SEC_TYPE_HDR_REG",
    5: "ACF_SEC_TYPE_HDR_DSP_CFG",
    6: "ACF_SEC_TYPE_HDR_DSP_FW",
    7: "ACF_SEC_TYPE_MULTIPLE_BIN",
    8: "ACF_SEC_TYPE_SKT_PROJECT",
    9: "ACF_SEC_TYPE_DSP_PROJECT",
    10: "ACF_SEC_TYPE_MONITOR",
}

BIN_HEADER_LEN = 60
BIN_DATA_TYPES = {
    0x00000000: "DATA_TYPE_REGISTER",
    0x00000010: "DATA_TYPE_DSP_REG",
    0x00000011: "DATA_TYPE_DSP_CFG",
    0x00000020: "DATA_TYPE_SOC_REG",
    0x00000021: "DATA_TYPE_SOC_APP",
    0x00000022: "DATA_TYPE_DSP_FW",
    0x00002000: "DATA_TYPE_MULTI_BINS",
}

AW88166_REGS = {
    0x00: "ID",
    0x01: "SYSST",
    0x02: "SYSINT",
    0x03: "SYSINTM",
    0x04: "SYSCTRL",
    0x05: "SYSCTRL2",
    0x06: "I2SCTRL1",
    0x07: "I2SCTRL2",
    0x08: "I2SCTRL3",
    0x09: "DACCFG1",
    0x0A: "DACCFG2",
    0x0B: "DACCFG3",
    0x0C: "DACCFG4",
    0x0D: "DACCFG5",
    0x0E: "DACCFG6",
    0x0F: "DACCFG7",
    0x14: "PWMCTRL1",
    0x15: "PWMCTRL2",
    0x16: "PWMCTRL3",
    0x17: "I2SCFG1",
    0x18: "DBGCTRL",
    0x20: "HAGCST",
    0x21: "VBAT",
    0x22: "TEMP",
    0x23: "PVDD_REG",
    0x40: "DSPMADD",
    0x41: "DSPMDAT",
    0x42: "WDT",
    0x47: "DSPCFG",
    0x4A: "DSPVCALB",
    0x4B: "CRCCTRL",
    0x60: "BSTCTRL1",
    0x61: "BSTCTRL2",
    0x62: "BSTCTRL3",
    0x63: "BSTCTRL4",
    0x64: "BSTCTRL5",
    0x65: "BSTCTRL6",
}


def cstr(raw: bytes) -> str:
    return raw.split(b"\x00", 1)[0].decode("utf-8", errors="replace")


def decode_reg_table(payload: bytes, reg_bytes: int, val_bytes: int) -> list[tuple[int, int]]:
    pairs: list[tuple[int, int]] = []
    step = reg_bytes + val_bytes
    if step <= 0:
        return pairs
    fmt_r = {1: "B", 2: "H", 4: "I"}.get(reg_bytes)
    fmt_v = {1: "B", 2: "H", 4: "I"}.get(val_bytes)
    if not fmt_r or not fmt_v:
        return pairs
    for pos in range(0, len(payload) - step + 1, step):
        r = struct.unpack_from("<" + fmt_r, payload, pos)[0]
        v = struct.unpack_from("<" + fmt_v, payload, pos + reg_bytes)[0]
        pairs.append((r, v))
    return pairs


def parse_aw_bin(blob: bytes) -> list[dict[str, Any]]:
    """Parse an AWBIN blob (single or MULTI_BINS) per aw88395_lib.c."""
    if len(blob) < BIN_HEADER_LEN:
        return []
    blocks: list[dict[str, Any]] = []

    def walk(buf: bytes, base_off: int) -> None:
        if len(buf) < BIN_HEADER_LEN:
            return
        fields = struct.unpack_from("<6I8s5I", buf, 0)
        chk, hdr_ver, dtype, dver, dlen, _ui, chip, rlen, vlen, addr, _, _ = fields
        if BIN_HEADER_LEN + dlen > len(buf):
            return
        calc_sum = sum(buf[4 : BIN_HEADER_LEN + dlen]) & 0xFFFFFFFF
        payload = buf[BIN_HEADER_LEN : BIN_HEADER_LEN + dlen]
        blk: dict[str, Any] = {
            "offset": base_off,
            "header_ver": hdr_ver,
            "data_type": dtype,
            "data_type_name": BIN_DATA_TYPES.get(dtype, f"0x{dtype:x}"),
            "data_len": dlen,
            "chip_type": cstr(chip),
            "reg_byte_len": rlen,
            "data_byte_len": vlen,
            "device_addr": addr,
            "checksum_ok": (calc_sum == chk),
            "reg_pairs": [],
        }
        if dtype == 0x00000000 and len(payload) >= 4:
            reg_num = struct.unpack_from("<I", payload, 0)[0]
            tbl = payload[4:]
            blk["reg_num_hdr"] = reg_num
            blk["reg_pairs"] = decode_reg_table(tbl, rlen or 2, vlen or 2)
        elif dtype in (0x00000010, 0x00000011) and len(payload) >= 12:
            dl_addr, reg_num, rec_bytes = struct.unpack_from("<3I", payload, 0)
            blk["download_addr"] = dl_addr
            blk["reg_num_hdr"] = reg_num
            blk["dsp_rec_bytes"] = rec_bytes
        elif dtype in (0x00000021, 0x00000022) and len(payload) >= 12:
            app_ver, dl_addr, app_bytes = struct.unpack_from("<3I", payload, 0)
            blk["app_version"] = app_ver
            blk["download_addr"] = dl_addr
            blk["app_bytes"] = app_bytes
        elif dtype == 0x00002000 and len(payload) >= 4:
            # aw_parse_one_of_multi_bins: bin_num followed by 8-byte (offset, size) descriptors
            sub_num = struct.unpack_from("<I", payload, 0)[0]
            blocks.append(blk)
            for idx in range(min(sub_num, 32)):
                if 4 + (idx + 1) * 8 > len(payload):
                    break
                sub_start, _sub_len = struct.unpack_from("<2I", payload, 4 + idx * 8)
                sub_off = BIN_HEADER_LEN + sub_start
                if 0 <= sub_off < len(buf):
                    walk(buf[sub_off:], base_off + sub_off)
            return
        blocks.append(blk)

    walk(blob, 0)
    return blocks


def format_reg_summary(addr: int, val: int) -> str:
    name = AW88166_REGS.get(addr, f"REG_0x{addr:02x}")
    notes: list[str] = []
    if addr == 0x04:
        notes.append(f"PWDN={val & 1}")
        notes.append(f"AMPPD={(val >> 1) & 1}")
        notes.append(f"DSPBY={'BYPASS' if ((val >> 2) & 1) else 'WORKING'}")
        notes.append(f"HMUTE={(val >> 8) & 1}")
    elif addr == 0x05:
        vol = val & 0x3FF
        notes.append(f"vol_code={vol} ({-vol * 0.125:.3f} dB)")
    return f"0x{addr:02x} ({name:<9s}) = 0x{val:04x}" + (f"  [{', '.join(notes)}]" if notes else "")


def decode_acf(path: pathlib.Path) -> int:
    data = path.read_bytes()
    hdr_sz = struct.calcsize(CFG_HDR_FMT)
    if len(data) < hdr_sz:
        print(f"ERROR: {path} too small ({len(data)} bytes)", file=sys.stderr)
        return 1

    hdr = struct.unpack_from(CFG_HDR_FMT, data, 0)
    file_id, proj, custom, ver, author_id, ddt_size, ddt_num, hdr_off, hdr_ver = hdr[:9]
    print(f"File: {path} ({len(data):,} bytes)")
    print(f"Header ID: 0x{file_id:08x} ({'OK' if file_id == ACF_FILE_ID else 'UNEXPECTED'})")
    print(f"Project:   {cstr(proj)!r} | Custom: {cstr(custom)!r} | Ver: {cstr(ver)!r} | Author: {author_id}")
    print(f"HDR ver:   0x{hdr_ver:08x} | ddt_num={ddt_num} | ddt_size={ddt_size} | hdr_offset={hdr_off}")

    dde_fmt = CFG_DDE_V1_FMT if hdr_ver == CFG_HDR_VER_V1 else CFG_DDE_V0_FMT
    dde_sz = struct.calcsize(dde_fmt)
    if ddt_num and ddt_size >= dde_sz * ddt_num and ddt_size % ddt_num == 0:
        dde_sz = ddt_size // ddt_num

    for idx in range(ddt_num):
        off = hdr_off + idx * dde_sz
        if off + struct.calcsize(dde_fmt) > len(data):
            print(f"[DDE {idx}] truncated at offset {off}")
            break
        row = struct.unpack_from(dde_fmt, data, off)
        d_type, d_name, dev_idx, dev_bus, dev_addr, dev_prof, sec_type, data_size, data_off, data_crc = row[:10]
        prof_str = cstr(row[10]) if hdr_ver == CFG_HDR_VER_V1 else f"profile#{dev_prof}"
        sec_name = ACF_SEC_TYPES.get(sec_type, str(sec_type))
        print(
            f"\n[DDE {idx}] dev={cstr(d_name)!r} idx={dev_idx} bus={dev_bus} i2c=0x{dev_addr:02x} "
            f"prof={prof_str!r} sec={sec_name} size={data_size} off=0x{data_off:x} crc=0x{data_crc:08x}"
        )
        if data_off + data_size > len(data):
            print("  ! payload out of file bounds")
            continue
        blob = data[data_off : data_off + data_size]
        if sec_type == 0:  # ACF_SEC_TYPE_REG raw pairs (int16/u16)
            for addr, val in decode_reg_table(blob, 2, 2):
                print("  " + format_reg_summary(addr, val))
        else:
            blocks = parse_aw_bin(blob)
            if not blocks:
                print(f"  (raw payload {len(blob)} bytes; no AWBIN header)")
            for b_idx, blk in enumerate(blocks):
                print(
                    f"  [AWBIN #{b_idx}] type={blk['data_type_name']} chip={blk['chip_type']!r} "
                    f"len={blk['data_len']} chk={'OK' if blk['checksum_ok'] else 'BAD'}"
                )
                for addr, val in blk["reg_pairs"]:
                    print("    " + format_reg_summary(addr, val))
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Decode Awinic aw88166_acf.bin containers.")
    ap.add_argument("acf", type=pathlib.Path, help="Path to aw88166_acf.bin")
    args = ap.parse_args()
    return decode_acf(args.acf)


if __name__ == "__main__":
    raise SystemExit(main())
