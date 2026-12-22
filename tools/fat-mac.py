"""Hilfen für den Mac-Bau unter Windows, die dort sonst Apples Werkzeuge übernehmen.

fat-mac.py stub <Bibliothek> <Ziel.tbd>       Link-Vorlage für Apple Silicon
fat-mac.py merge <Ziel> <Intel> <Apple Silicon>   eine Datei für beide
"""
import runpy
import struct
import sys
from pathlib import Path

ALIGN = 14  # 16 KB, so groß sind die Speicherseiten bei Apple Silicon

if sys.argv[1] == "stub":
    macho = runpy.run_path(str(Path(__file__).with_name("check-mac.py")), run_name="hilfe")["MachO"]
    lib = macho(sys.argv[2], 0x01000007)
    symbols = ", ".join(f"'{s}'" for s in sorted(lib.exports))
    Path(sys.argv[3]).write_text(
        "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-macos ]\n"
        f"install-name: '{lib.id}'\nexports:\n  - targets: [ arm64-macos ]\n    symbols: [ {symbols} ]\n...\n",
        encoding="ascii", newline="\n")
else:
    parts = [Path(p).read_bytes() for p in sys.argv[3:]]
    head, body, pos = struct.pack(">2I", 0xCAFEBABE, len(parts)), b"", 1 << ALIGN
    for part in parts:
        cpu, sub = struct.unpack("<2I", part[4:12])
        head += struct.pack(">5I", cpu, sub, pos, len(part), ALIGN)
        padding = -len(part) % (1 << ALIGN)
        body += part + b"\0" * padding
        pos += len(part) + padding
    body = body[:len(body) - padding]
    Path(sys.argv[2]).write_bytes(head.ljust(1 << ALIGN, b"\0") + body)
