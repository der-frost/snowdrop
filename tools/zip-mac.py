"""Packt das .plugin-Bundle mit Unix-Rechten, die Windows sonst weglässt."""
import sys
import zipfile
from pathlib import Path

bundle, target = Path(sys.argv[1]), Path(sys.argv[2])
with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as z:
    for path in [bundle, *sorted(bundle.rglob("*"))]:
        name = path.relative_to(bundle.parent).as_posix()
        info = zipfile.ZipInfo(name + ("/" if path.is_dir() else ""), (2026, 1, 1, 0, 0, 0))
        info.create_system = 3  # Unix
        if path.is_dir():
            info.external_attr = (0o40755 << 16) | 0x10
            z.writestr(info, b"")
        else:
            info.external_attr = (0o100755 if path.parent.name == "MacOS" else 0o100644) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, path.read_bytes())
print(target.name, target.stat().st_size, "Bytes")
