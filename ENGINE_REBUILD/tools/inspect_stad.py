"""Read-only inventory of the two Nikolai voice-bank containers."""

from __future__ import annotations

import argparse
import struct
from pathlib import Path


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def cstring(data: bytes, offset: int, size: int = 64) -> str:
    return data[offset : offset + size].split(b"\0", 1)[0].decode("latin1", "replace")


def inspect(path: Path) -> None:
    data = path.read_bytes()
    print(f"## {path.name}")
    print(f"size={len(data)} bytes")
    print(f"header={data[:4].hex(' ')}")
    if data[:4] == bytes.fromhex("9c 3e a4 00"):
        print(
            "section-map="
            f"slot0(id=0x{u32(data, 8):08X}, file=0x{u32(data, 12):X}, size=0x{u32(data, 0):X}), "
            f"slot1(id=0x{u32(data, 16):08X}, file=0x{u32(data, 20):X}, size=0x{u32(data, 4):X})"
        )
    else:
        print(f"legacy-header-words={data[:16].hex(' ')}")

    markers = [b"Fenetres_de_Hanning", b"Huffman", b"Nicolai", b"nicolai", b"nbr16aci"]
    for marker in markers:
        offsets = []
        start = 0
        while True:
            found = data.find(marker, start)
            if found < 0:
                break
            offsets.append(found)
            start = found + 1
        if offsets:
            print(f"{marker.decode('latin1')}: " + ", ".join(f"0x{x:X}" for x in offsets[:12]))

    # The 2004 STAD container starts with a compact table of fixed-size voice names.
    if data[:4] == bytes.fromhex("9c 3e a4 00"):
        print("format=STAD-2004 candidate")
        print("voice-table candidates:")
        for offset in range(0x20, min(0x400, len(data)), 0x10):
            name = cstring(data, offset, 16)
            if name and all(32 <= ord(ch) < 127 for ch in name):
                print(f"  0x{offset:04X}: {name}")

    print()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path, help="DIGALO NIKOLAI project root")
    args = parser.parse_args()
    for relative in (
        Path("Elan") / "nicolai16.dat",
        Path("Digalo 2000 Russian") / "russian" / "data" / "NICOLAI.DAT",
    ):
        path = args.root / relative
        if not path.is_file():
            print(f"missing: {path}")
            continue
        inspect(path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
