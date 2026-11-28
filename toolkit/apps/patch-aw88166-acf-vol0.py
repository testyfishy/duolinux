#!/usr/bin/env python3
"""Patch aw883xx_acf.bin profile#0 SYSCTRL2 (0x05) 0x800b -> 0x8000 with exact CRCs."""

from __future__ import annotations

import argparse
import pathlib
import struct
import sys

ACF_FILE_ID = 0x0A15F908
CFG_HDR_FMT = "<I24s16s4s8I"
CFG_DDE_V0_FMT = "<I16sHHHH4I5I"
CRC_OFFSET_IN_DDE = struct.calcsize("<I16sHHHH3I")  # 40
BIN_HEADER_LEN = 60
AW88395_CRC8_POLYNOMIAL = 0x8C


def make_crc8_lsb_table(poly: int = AW88395_CRC8_POLYNOMIAL) -> list[int]:
    table: list[int] = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c >> 1) ^ poly) if (c & 1) else (c >> 1)
        table.append(c & 0xFF)
    return table


def crc8_lsb(table: list[int], data: bytes | bytearray | memoryview, crc: int = 0) -> int:
    for b in data:
        crc = table[(crc ^ b) & 0xFF]
    return crc


def awbin_sum(buf: bytes | bytearray, off: int, total_len: int) -> int:
    return sum(buf[off + 4 : off + total_len]) & 0xFFFFFFFF


def main() -> int:
    ap = argparse.ArgumentParser(description="Patch profile#0 SYSCTRL2 0x800b in aw883xx_acf.bin")
    ap.add_argument("src", type=pathlib.Path)
    ap.add_argument("dst", type=pathlib.Path)
    ap.add_argument("--val", default="0x8001", help="Target 16-bit SYSCTRL2 value (default: 0x8001)")
    args = ap.parse_args()
    target_val = int(args.val, 16)

    buf = bytearray(args.src.read_bytes())
    hdr = struct.unpack_from(CFG_HDR_FMT, buf, 0)
    file_id, _proj, _custom, _ver, _auth, ddt_size, ddt_num, hdr_off, hdr_ver = hdr[:9]
    if file_id != ACF_FILE_ID or hdr_ver != 1:
        raise RuntimeError(f"Unexpected ACF header: id=0x{file_id:08x}, ver=0x{hdr_ver:08x}")

    dde_sz = ddt_size // ddt_num
    if dde_sz < struct.calcsize(CFG_DDE_V0_FMT):
        raise RuntimeError(f"Unexpected DDE size {dde_sz}")

    tbl = make_crc8_lsb_table()

    # Pre-flight: verify all stock DDE CRCs and AWBIN checksums before editing
    for idx in range(ddt_num):
        dde_off = hdr_off + idx * dde_sz
        row = struct.unpack_from(CFG_DDE_V0_FMT, buf, dde_off)
        _dt, _dn, dev_idx, _bus, _addr, dev_prof, sec_type, data_size, data_off, data_crc = row[:10]
        calc_crc = crc8_lsb(tbl, buf[data_off : data_off + data_size], 0)
        if calc_crc != data_crc:
            raise RuntimeError(
                f"Pre-flight CRC mismatch at DDE {idx}: got 0x{calc_crc:02x}, expected 0x{data_crc:02x}"
            )
        outer_chk, _hv, outer_type, _dv, outer_dlen = struct.unpack_from("<5I", buf, data_off)
        calc_outer = awbin_sum(buf, data_off, BIN_HEADER_LEN + outer_dlen)
        if calc_outer != outer_chk:
            raise RuntimeError(
                f"Pre-flight outer AWBIN sum mismatch at DDE {idx}: 0x{calc_outer:08x} != 0x{outer_chk:08x}"
            )
        print(f"Pre-flight OK DDE[{idx}] idx={dev_idx} profile#{dev_prof} sec={sec_type} crc=0x{data_crc:02x} outer_sum=0x{outer_chk:08x}")

    patched = 0
    for idx in range(ddt_num):
        dde_off = hdr_off + idx * dde_sz
        row = struct.unpack_from(CFG_DDE_V0_FMT, buf, dde_off)
        dev_idx, dev_prof, data_size, data_off = row[2], row[5], row[7], row[8]
        if dev_prof != 0:
            continue

        outer_fields = struct.unpack_from("<6I8s5I", buf, data_off)
        outer_type, outer_dlen = outer_fields[2], outer_fields[4]
        if outer_type != 0x00002000:
            raise RuntimeError(f"Expected MULTI_BINS at DDE {idx}, got 0x{outer_type:x}")

        sub_num = struct.unpack_from("<I", buf, data_off + BIN_HEADER_LEN)[0]
        if sub_num < 1:
            raise RuntimeError(f"No sub-bins in DDE {idx}")
        sub0_start, _sub0_len = struct.unpack_from("<2I", buf, data_off + BIN_HEADER_LEN + 4)
        reg_off = data_off + BIN_HEADER_LEN + sub0_start

        r_fields = struct.unpack_from("<6I8s5I", buf, reg_off)
        r_chk, _rhv, r_type, _rdv, r_dlen, _ui, _chip, rlen, vlen = r_fields[:9]
        if r_type != 0x00000000 or rlen != 2 or vlen != 2:
            raise RuntimeError(f"Unexpected reg sub-bin at DDE {idx}: type=0x{r_type:x}, rlen={rlen}, vlen={vlen}")

        if awbin_sum(buf, reg_off, BIN_HEADER_LEN + r_dlen) != r_chk:
            raise RuntimeError(f"Pre-flight sub-bin 0 checksum failed at DDE {idx}")

        reg_num = struct.unpack_from("<I", buf, reg_off + BIN_HEADER_LEN)[0]
        found = False
        for k in range(reg_num):
            pos = reg_off + BIN_HEADER_LEN + 4 + k * 4
            reg_addr, reg_val = struct.unpack_from("<HH", buf, pos)
            if reg_addr == 0x05:
                if reg_val != 0x800B:
                    raise RuntimeError(f"DDE {idx} reg 0x05 expected 0x800b, got 0x{reg_val:04x}")
                struct.pack_into("<H", buf, pos + 2, target_val)
                found = True
                break
        if not found:
            raise RuntimeError(f"DDE {idx}: reg 0x05 not found")

        new_r_chk = awbin_sum(buf, reg_off, BIN_HEADER_LEN + r_dlen)
        struct.pack_into("<I", buf, reg_off, new_r_chk)

        new_outer_chk = awbin_sum(buf, data_off, BIN_HEADER_LEN + outer_dlen)
        struct.pack_into("<I", buf, data_off, new_outer_chk)

        new_crc = crc8_lsb(tbl, buf[data_off : data_off + data_size], 0)
        struct.pack_into("<I", buf, dde_off + CRC_OFFSET_IN_DDE, new_crc)
        patched += 1
        print(
            f"Patched DDE[{idx}] (dev_idx={dev_idx}, profile#0): 0x05 0x800b->0x{target_val:04x} | "
            f"sub0_sum=0x{new_r_chk:08x} outer_sum=0x{new_outer_chk:08x} crc8=0x{new_crc:02x}"
        )

    if patched != 2:
        raise RuntimeError(f"Expected 2 profile#0 DDE entries patched, got {patched}")

    args.dst.parent.mkdir(parents=True, exist_ok=True)
    args.dst.write_bytes(bytes(buf))
    print(f"Wrote {args.dst} ({len(buf):,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
