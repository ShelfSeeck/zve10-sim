#!/usr/bin/env python3
"""Patch original libIMDB.so to disable only hardware-incompatible services (liro.ko, InfraRemote*, InfraStreamingUsb)."""
import sys
from io import BytesIO
from pathlib import Path
from elftools.elf.elffile import ELFFile


def patch_imdb(src: Path, dst: Path) -> int:
    raw = bytearray(src.read_bytes())
    elf = ELFFile(BytesIO(bytes(raw)))
    syms = {s.name: s for s in elf.get_section_by_name(".dynsym").iter_symbols()}
    imdb_base = syms["imdb_raw"]["st_value"]

    def entry_offset(addr: int) -> int:
        for seg in elf.iter_segments():
            if seg["p_type"] == "PT_LOAD" and seg["p_vaddr"] <= addr < seg["p_vaddr"] + seg["p_filesz"]:
                return seg["p_offset"] + addr - seg["p_vaddr"]
        raise ValueError(f"Unmapped address 0x{addr:x}")

    def entry_string(addr: int) -> str:
        start = entry_offset(addr)
        return bytes(raw[start:raw.index(b"\0", start)]).decode()

    patched = 0
    for i in range(300):
        off = entry_offset(imdb_base + 0x84 + i * 0x2c)
        if int.from_bytes(raw[off:off + 4], "little") == 40:
            break
        name = entry_string(int.from_bytes(raw[off + 16:off + 20], "little"))
        if any(k in name for k in ("liro.ko", "InfraRemote", "InfraStreamingUsb")):
            field = off + 8
            targets = int.from_bytes(raw[field:field + 4], "little")
            raw[field:field + 4] = (targets & ~2).to_bytes(4, "little")
            patched += 1
    dst.write_bytes(bytes(raw))
    return patched


if __name__ == "__main__":
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    n = patch_imdb(src, dst)
    print(f"Patched {dst} ({n} entries disabled)")
