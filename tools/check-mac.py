"""Prüft ein Mac-Plugin gegen ein echtes OBS.app, ohne einen Mac zu brauchen.

check-mac.py <Plugin> <OBS.app/Contents> <Qt-Bibliotheken> <x86_64|arm64>

Das OBS.app ist die Intel-Version. Für Apple Silicon kommen die Qt-Funktionen
deshalb aus dem Qt-Paket für beide Prozessoren, die OBS-Funktionen aus der
Intel-Version (gleiche Namen, aber nicht am echten Apple-Silicon-OBS geprüft).

Jede benutzte Bibliothek muss im OBS.app oder im System liegen, und jede
benutzte Funktion muss dort wirklich vorhanden sein.
"""
import hashlib
import struct
import sys
from pathlib import Path

X86_64 = 0x01000007
ARM64 = 0x0100000C


def thin(data, wanted):
    """Bei Universal-Dateien nur den passenden Teil nehmen."""
    if data[:4] == b"\xca\xfe\xba\xbe":
        for i in range(struct.unpack(">I", data[4:8])[0]):
            cpu, _, off, size, _ = struct.unpack(">5I", data[8 + i * 20:28 + i * 20])
            if cpu == wanted:
                return data[off:off + size]
        raise SystemExit("Prozessortyp fehlt in der Datei")
    return data


def uleb(data, pos):
    value = shift = 0
    while True:
        byte = data[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if not byte & 0x80:
            return value, pos


def trie(data):
    names, todo = set(), [(0, b"")]
    while data and todo:
        pos, prefix = todo.pop()
        size, pos = uleb(data, pos)
        if size:
            names.add(prefix.decode())
        pos += size
        count = data[pos]
        pos += 1
        for _ in range(count):
            end = data.index(b"\0", pos)
            label = data[pos:end]
            child, pos = uleb(data, end + 1)
            todo.append((child, prefix + label))
    return names


class MachO:
    def __init__(self, path, wanted):
        d = self.data = thin(Path(path).read_bytes(), wanted)
        self.signature = None
        magic, self.cpu, _, self.type, ncmds = struct.unpack("<5I", d[:20])
        if magic != 0xFEEDFACF:
            raise SystemExit(f"keine Mach-O-Datei: {path}")
        self.libs, self.id, self.minos, self.exports, self.undefined = [], None, None, set(), []
        self.reexports = []
        pos, symtab = 32, None
        for _ in range(ncmds):
            cmd, size = struct.unpack("<II", d[pos:pos + 8])
            if cmd in (0xC, 0xD, 0x80000018, 0x8000001F):
                off = struct.unpack("<I", d[pos + 8:pos + 12])[0]
                name = d[pos + off:pos + size].split(b"\0")[0].decode()
                if cmd == 0xD:
                    self.id = name
                else:
                    self.libs.append(name)
                    if cmd == 0x8000001F:
                        self.reexports.append(name)
            elif cmd == 0x1D:
                self.signature = struct.unpack("<II", d[pos + 8:pos + 16])
            elif cmd == 0x2:
                symtab = struct.unpack("<4I", d[pos + 8:pos + 24])
            elif cmd == 0x32:
                v = struct.unpack("<I", d[pos + 12:pos + 16])[0]
                self.minos = f"{v >> 16}.{(v >> 8) & 255}"
            elif cmd == 0x80000022:
                off, length = struct.unpack("<II", d[pos + 40:pos + 48])
                self.exports |= trie(d[off:off + length])
            elif cmd == 0x80000033:
                off, length = struct.unpack("<II", d[pos + 8:pos + 16])
                self.exports |= trie(d[off:off + length])
            pos += size
        if symtab:
            symoff, nsyms, stroff, _ = symtab
            for i in range(nsyms):
                strx, typ, _, desc, _ = struct.unpack("<IBBHQ", d[symoff + i * 16:symoff + i * 16 + 16])
                if typ & 0xE0 or typ & 0x0E or not typ & 1:
                    continue  # nur undefinierte, externe Symbole
                start = stroff + strx
                name = d[start:d.index(b"\0", start)].decode()
                self.undefined.append((name, desc >> 8, bool(desc & 0x40)))


def signature_ok(macho):
    """Rechnet die Prüfsummen der Signatur nach. Apple Silicon startet nichts ohne."""
    if not macho.signature:
        return False
    d, start = macho.data, macho.signature[0]
    for i in range(struct.unpack(">I", d[start + 8:start + 12])[0]):
        off = start + struct.unpack(">I", d[start + 16 + i * 8:start + 20 + i * 8])[0]
        magic, _, _, _, hashes, _, _, slots, limit = struct.unpack(">9I", d[off:off + 36])
        if magic != 0xFADE0C02:
            continue
        size, kind, _, shift = d[off + 36:off + 40]
        if kind != 2 or limit != start:
            return False
        page = 1 << shift
        return all(hashlib.sha256(d[n * page:min((n + 1) * page, limit)]).digest()
                   == d[off + hashes + n * size:off + hashes + (n + 1) * size] for n in range(slots))
    return False


def main():
    path, app, qt = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    cpu = {"x86_64": X86_64, "arm64": ARM64}[sys.argv[4]]
    plugin = MachO(path, cpu)
    errors = []
    if plugin.cpu != cpu:
        errors.append("falscher Prozessortyp")
    print(f"{sys.argv[4]}, Mindestversion macOS: {plugin.minos}")
    if cpu == ARM64:
        good = signature_ok(plugin)
        print("  Signatur:", "gültig (ohne Apple-Konto)" if good else "fehlt oder falsch")
        if not good:
            errors.append("Signatur")

    known = {}
    for lib in plugin.libs:
        if lib.startswith(("/usr/lib/", "/System/")):
            known[lib] = None
            print("  System:", lib)
            continue
        file = app / "Frameworks" / lib.removeprefix("@rpath/")
        if not file.is_file():
            errors.append(f"fehlt im OBS.app: {lib}")
            continue
        if cpu == ARM64 and file.name.startswith("Qt"):
            known[lib] = MachO(qt / f"{file.name}.dylib", ARM64).exports
        else:
            known[lib] = MachO(file, X86_64).exports
        print(f"  OBS.app: {lib} ({len(known[lib])} Funktionen)")

    checked = 0
    for name, ordinal, weak in plugin.undefined:
        if not 1 <= ordinal <= len(plugin.libs):
            errors.append(f"ohne feste Bibliothek: {name} ({ordinal})")
            continue
        lib = plugin.libs[ordinal - 1]
        exports = known.get(lib)
        if exports is None:
            continue
        checked += 1
        if name not in exports and not weak:
            errors.append(f"{name} fehlt in {lib}")
    print(f"  {checked} Funktionen aus OBS und Qt geprüft, {len(plugin.undefined) - checked} aus dem System")

    for need in ("_obs_module_load", "_obs_module_unload", "_obs_module_ver", "_obs_module_set_pointer",
                 "_obs_module_set_locale", "_obs_module_free_locale"):
        if need not in plugin.exports:
            errors.append(f"Plugin stellt {need} nicht bereit")

    for e in errors:
        print("FEHLER", e)
    print("Prüfung bestanden" if not errors else f"{len(errors)} Fehler")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
