"""Copy all save slots to a new archive. Never modify the original card."""
import argparse
import filecmp
import shutil
import json
import struct
import zlib
from pathlib import Path


def inspect(data):
    if len(data) not in range(136, 617, 8):
        return None
    magic, version, sequence, schema, day = struct.unpack_from("<IH2xIII", data)
    if magic != 0x50455431 or not 19 <= version <= 34:
        return None
    if not any(zlib.crc32(data[:-tail]) == struct.unpack_from("<I", data, len(data)-tail)[0]
               for tail in (4, 8)):
        return None
    return dict(version=version, sequence=sequence, schema=schema, day=day)


def rescue(card, output, slot=None):
    source = card.resolve(strict=True)
    dest = output.resolve()
    if dest.is_relative_to(source):
        raise ValueError("Choose a new destination outside the source")
    files = {}
    for path in source.iterdir():
        name = path.name.lower()
        if name not in {f"state_{key}.bin" for key in "abcd"}:
            continue
        if name in files or path.is_symlink() or not path.is_file():
            raise ValueError(f"Ambiguous save path: {path}")
        files[name] = path
    if not files:
        raise ValueError("No slots found")
    dest.mkdir(exist_ok=False)
    archive = dest / "original"
    archive.mkdir()
    inventory = {}
    for name, path in files.items():
        target = archive / name
        with path.open("rb") as src, target.open("xb") as dst:
            shutil.copyfileobj(src, dst)
        if not filecmp.cmp(path, target, shallow=False):
            raise OSError(f"Archive verification failed: {name}")
        inventory[name] = inspect(target.read_bytes()) if target.stat().st_size <= 616 else None
    (dest / "slots.json").write_text(json.dumps(inventory, indent=2))
    if slot:
        name = f"state_{slot.lower()}.bin"
        if not inventory.get(name):
            raise ValueError("Missing or invalid slot. Only the backup was created")
        # The player chooses the project/day. Never guess across schemas.
        output_dir = dest / "restore"
        output_dir.mkdir()
        (output_dir / "state_a.bin").write_bytes((archive / name).read_bytes())
    return inventory


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("card", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--slot", choices=list("ABCD"))
    args = parser.parse_args()
    print(json.dumps(rescue(args.card, args.output, args.slot), indent=2))
