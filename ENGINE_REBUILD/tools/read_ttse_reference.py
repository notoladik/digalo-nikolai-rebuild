"""Inspect the small reference dump emitted by original_stad_probe."""

from __future__ import annotations

import argparse
import struct
from pathlib import Path


HEADER = struct.Struct("<4I")
MAGIC = 0x31524D54  # 'TMR1'


def utf16z(record: bytes, offset: int) -> str:
    end = len(record)
    for position in range(offset, len(record) - 1, 2):
        if record[position : position + 2] == b"\0\0":
            end = position
            break
    return record[offset:end].decode("utf-16le", "replace")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    data = args.path.read_bytes()
    if len(data) < HEADER.size:
        raise SystemExit("reference file is too small")
    magic, version, count, record_size = HEADER.unpack_from(data)
    if magic != MAGIC or version != 1 or record_size != 0xB28:
        raise SystemExit("unsupported TTSE reference format")
    expected = HEADER.size + count * record_size
    if len(data) != expected:
        raise SystemExit(f"size mismatch: expected {expected}, got {len(data)}")
    print(f"records={count} record_size=0x{record_size:X}")
    for index in range(count):
        record = data[HEADER.size + index * record_size : HEADER.size + (index + 1) * record_size]
        guid = struct.unpack_from("<4I", record, 0)
        print(f"[{index}] guid=" + "-".join(f"{word:08X}" for word in guid))
        for offset in (0x10, 0x21C, 0x438, 0x646, 0x6C6, 0x8D2):
            print(f"  0x{offset:04X}: {utf16z(record, offset)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
