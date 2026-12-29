"""Extract the embedded TTSEMODEINFO records from an STAD voice bank.

This is the first standalone STAD extraction step. The record bytes are
validated against the original DLL probe: the three records in nicolai16.dat
are 0xB28 bytes each and are spaced by 0xB50 bytes in the slot-1 metadata
region.
"""

from __future__ import annotations

import argparse
import struct
from pathlib import Path


HEADER = struct.Struct("<6I")
REFERENCE_HEADER = struct.Struct("<4I")
REFERENCE_MAGIC = 0x31524D54  # 'TMR1'
STAD_ID = 0xA4F22A56
RECORD_SIZE = 0xB28
RECORD_STRIDE = 0xB50
ELAN_SPEECH = "ELAN Speech".encode("utf-16le")


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def write_reference(path: Path, records: list[bytes]) -> None:
    with path.open("wb") as stream:
        stream.write(REFERENCE_HEADER.pack(REFERENCE_MAGIC, 1, len(records), RECORD_SIZE))
        for record in records:
            stream.write(record)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("bank", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    data = args.bank.read_bytes()
    if len(data) < 0x20:
        raise SystemExit("STAD file is too small")

    slot0_size, slot1_size, slot0_id, slot0_offset, slot1_id, slot1_offset = HEADER.unpack_from(data)
    if slot0_id != STAD_ID or slot1_id != STAD_ID:
        raise SystemExit("unexpected STAD section id")
    if slot1_offset + slot1_size > len(data):
        raise SystemExit("slot-1 range exceeds file")

    slot1 = data[slot1_offset : slot1_offset + slot1_size]
    candidates: list[int] = []
    search_from = 0
    while True:
        hit = slot1.find(ELAN_SPEECH, search_from)
        if hit < 0:
            break
        candidate = hit - 0x10
        if candidate >= 0 and candidate + RECORD_SIZE <= len(slot1):
            candidates.append(candidate)
        search_from = hit + 2

    starts: list[int] = []
    for candidate in candidates:
        if all(candidate + RECORD_STRIDE * n in candidates for n in range(3)):
            starts.append(candidate)
    if len(starts) != 1:
        raise SystemExit(f"expected one 3-record mode table, found {len(starts)}")

    start = starts[0]
    records = [slot1[start + RECORD_STRIDE * n : start + RECORD_STRIDE * n + RECORD_SIZE] for n in range(3)]
    if any(len(record) != RECORD_SIZE for record in records):
        raise SystemExit("truncated TTSEMODEINFO record")
    if any(record[0x10 : 0x10 + len(ELAN_SPEECH)] != ELAN_SPEECH for record in records):
        raise SystemExit("mode table signature check failed")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    write_reference(args.output, records)
    print(f"section_id=0x{slot1_id:08X} slot1_file=0x{slot1_offset:X} slot1_size=0x{slot1_size:X}")
    print(f"mode_table_file=0x{slot1_offset + start:X} mode_table_relative=0x{start:X}")
    print(f"records={len(records)} record_size=0x{RECORD_SIZE:X} stride=0x{RECORD_STRIDE:X}")
    print(f"wrote={args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
