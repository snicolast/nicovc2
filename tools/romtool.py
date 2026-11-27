"""Extracts the memory regions of Virtua Cop 2 (vcop2, Sega Model 2A-CRX)
from the original zip, without modifying it. Writes flat binaries to data/.

Chips are looked up by CRC, so the file names inside the zip do not matter.
The layout (which chip goes where, and how they interleave) follows the
board: two 16-bit chips side by side make one 32-bit bus.

Usage: python tools/romtool.py <path to vcop2.zip> [output folder]
"""
import os
import sys
import zipfile
import zlib

# (file name, crc32, offset) per region. stride/chunk say how the chips
# interleave: stride 4, chunk 2 = two 16-bit chips forming a 32-bit word
# (low half at +0, high half at +2; the i960 is little-endian).
# swap = byte-swap each 16-bit word (the 68000 sound CPU is big-endian).
REGIONS = {
    # i960 program, mapped at 0x00000000
    "program": dict(stride=4, chunk=2, swap=False, files=[
        ("epr-18524.12", 0x1858988B, 0x000000), ("epr-18525.13", 0x0C13DF3F, 0x000002),
        ("epr-18518.14", 0x7842951B, 0x100000), ("epr-18519.15", 0x31A30EDC, 0x100002)]),
    # Data ROM, mapped at 0x02000000 (the last 1 MB is mirrored 3 times, see MIRRORS)
    "data": dict(stride=4, chunk=2, swap=False, files=[
        ("mpr-18516.10", 0xA3928FF0, 0x000000), ("mpr-18517.11", 0x4BD73DA4, 0x000002),
        ("mpr-18514.8", 0x791283C5, 0x400000), ("mpr-18515.9", 0x6BA1FFEC, 0x400002),
        ("mpr-18522.6", 0x61D18536, 0x800000), ("mpr-18523.7", 0x61D08DC4, 0x800002),
        ("epr-18520.4", 0x1D4EC5E8, 0xC00000), ("epr-18521.5", 0xB8B3781C, 0xC00002)]),
    # 3D models read by the geometry processor
    "polygons": dict(stride=4, chunk=2, swap=False, files=[
        ("mpr-18513.16", 0x777A3633, 0x000000), ("mpr-18510.20", 0xE83DE997, 0x000002)]),
    "textures": dict(stride=4, chunk=2, swap=False, files=[
        ("mpr-18512.25", 0xD9BC7E71, 0x000000), ("mpr-18511.24", 0xCAE77A4F, 0x000002)]),
    "sound_program": dict(stride=1, chunk=1, swap=True, files=[
        ("epr-18530.30", 0xAC9C8357, 0)]),
    "sound_samples": dict(stride=1, chunk=1, swap=True, files=[
        ("mpr-18529.31", 0xF76715B1, 0x000000), ("mpr-18528.32", 0x287A2F9A, 0x200000),
        ("mpr-18527.36", 0xE6A49314, 0x400000), ("mpr-18526.37", 0x6516D9B5, 0x600000)]),
    # Shared by every Model 2 board (CPU board): TGP tables
    "tgp_tables": dict(stride=4, chunk=2, swap=False, files=[
        ("opr-14742a.45", 0x90C6B117, 0x00000), ("opr-14743a.46", 0xAE7F446B, 0x00002)]),
    # 1/x table at 0x00000, 1/sqrt(x) table at 0x40000
    "math_tables": dict(stride=4, chunk=2, swap=False, files=[
        ("opr-14744.58", 0x730EA9E0, 0x00000), ("opr-14745.59", 0x4C934D96, 0x00002),
        ("opr-14746.62", 0x2A266CBD, 0x40000), ("opr-14747.63", 0xA4AD5E19, 0x40002)]),
    # Model 2A video board, linked to the 315-5645 chip (purpose not known yet)
    "video_unk": dict(stride=4, chunk=1, swap=False, files=[
        ("mpr-16310.15", 0xC078A780, 0), ("mpr-16311.16", 0x452A492B, 1),
        ("mpr-16312.14", 0xA25FEF5B, 2)]),
}

# region: (source offset, length, [destination offsets])
MIRRORS = {"data": (0xC00000, 0x100000, [0xD00000, 0xE00000, 0xF00000])}


def byteswap16(data):
    b = bytearray(data)
    b[0::2], b[1::2] = data[1::2], data[0::2]
    return bytes(b)


def build_region(zf, by_crc, spec):
    parts = []
    for name, crc, off in spec["files"]:
        data = zf.read(by_crc[crc])
        if zlib.crc32(data) != crc:
            raise SystemExit(f"Bad CRC in {by_crc[crc].filename} ({name})")
        if spec["swap"]:
            data = byteswap16(data)
        parts.append((off, data))
    stride, chunk = spec["stride"], spec["chunk"]
    size = max(off - off % stride + len(d) * stride // chunk for off, d in parts)
    out = bytearray(size)
    for off, data in parts:
        base, lane = off - off % stride, off % stride
        if stride == chunk:
            out[base:base + len(data)] = data
            continue
        for i in range(0, len(data), chunk):
            p = base + (i // chunk) * stride + lane
            out[p:p + chunk] = data[i:i + chunk]
    return out


def check_set(zf, by_crc):
    """Every chip of every region, before anything is written."""
    missing = [name for spec in REGIONS.values() for name, crc, _ in spec["files"] if crc not in by_crc]
    if not missing:
        return
    total = sum(len(spec["files"]) for spec in REGIONS.values())
    lines = [f"{zf.filename} is not a complete Virtua Cop 2 ROM (vcop2)."]
    if len(missing) > 8:
        lines.append(f"{len(missing)} of its {total} chips are missing: this is another game or another version.")
    else:
        lines.append("Missing (looked up by CRC):")
        lines += [f"  {name}" for name in missing]
    raise SystemExit("\n".join(lines))


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    outdir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "..", "data")
    with zipfile.ZipFile(sys.argv[1]) as zf:
        by_crc = {info.CRC: info for info in zf.infolist()}
        check_set(zf, by_crc)
        os.makedirs(outdir, exist_ok=True)
        # program.bin last: the build takes data/program.bin as "already extracted"
        for region in sorted(REGIONS, key=lambda r: r == "program"):
            data = build_region(zf, by_crc, REGIONS[region])
            if region in MIRRORS:
                src, length, dests = MIRRORS[region]
                end = max(dests) + length
                data.extend(bytes(max(0, end - len(data))))
                for d in dests:
                    data[d:d + length] = data[src:src + length]
            with open(os.path.join(outdir, region + ".bin"), "wb") as f:
                f.write(data)
            print(f"{region:14} {len(data):>10} bytes")


if __name__ == "__main__":
    main()
