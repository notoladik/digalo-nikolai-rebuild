"""Inventory embedded resource names and section-relative pointer candidates.

This is deliberately an inspection tool, not a decoder.  The original SycStad
loader resolves resource objects through (section id, slot, relative offset),
then interprets the returned bytes according to the resource type.  Keeping
the inventory separate lets us validate those pointers before implementing
the acoustic-resource formats.
"""

from __future__ import annotations

import argparse
import re
import struct
from dataclasses import dataclass
from pathlib import Path


SECTION_ID = 0xA4F22A56
PATH_RE = re.compile(rb"(?i)[a-z]:\\[^\x00\r\n]{2,180}\\(?:[^\\\x00\r\n]+\.(?:dsc|axm|seg|ana|rgl))\x00")


@dataclass(frozen=True)
class Segment:
    section_id: int
    file_offset: int
    size: int


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def parse_segments(data: bytes) -> tuple[Segment, Segment]:
    slot0 = Segment(u32(data, 8), u32(data, 12), u32(data, 0))
    slot1 = Segment(u32(data, 16), u32(data, 20), u32(data, 4))
    for segment in (slot0, slot1):
        if segment.file_offset + segment.size > len(data):
            raise ValueError("STAD segment exceeds file")
    if slot0.section_id != SECTION_ID or slot1.section_id != SECTION_ID:
        raise ValueError("unexpected Nikolai section id")
    return slot0, slot1


def resolve_candidate(segments: tuple[Segment, Segment], relative: int) -> list[tuple[int, int]]:
    result = []
    for slot, segment in enumerate(segments):
        if relative < segment.size:
            result.append((slot, segment.file_offset + relative))
    return result


def inspect(path: Path) -> None:
    data = path.read_bytes()
    segments = parse_segments(data)
    print(f"## {path.name}")
    print(f"slot0=file:0x{segments[0].file_offset:X}/size:0x{segments[0].size:X}")
    print(f"slot1=file:0x{segments[1].file_offset:X}/size:0x{segments[1].size:X}")

    matches = list(PATH_RE.finditer(data))
    for match in matches:
        path_text = match.group().decode("latin1")
        file_offset = match.start()
        candidates: list[str] = []
        # Resource descriptors commonly put their section-id/offset pair
        # shortly after the path string.  Report only bounded, resolvable
        # candidates; the decoder will validate the full descriptor later.
        scan_end = min(len(data) - 8, match.end() + 0x240)
        for offset in range((match.end() + 3) & ~3, scan_end, 4):
            if u32(data, offset) != SECTION_ID:
                continue
            relative = u32(data, offset + 4)
            if relative == 0:
                continue
            for slot, resolved in resolve_candidate(segments, relative):
                candidates.append(
                    f"slot{slot}:rel=0x{relative:X}->file=0x{resolved:X}"
                )
        unique_candidates = list(dict.fromkeys(candidates))
        suffix = " ; pointers=" + ", ".join(unique_candidates[:8]) if unique_candidates else ""
        if len(unique_candidates) > 8:
            suffix += f", ... ({len(unique_candidates)} total)"
        print(f"file=0x{file_offset:X} {path_text}{suffix}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("path", type=Path, help="STAD voice bank")
    args = parser.parse_args()
    inspect(args.path)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
