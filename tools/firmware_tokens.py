"""Compare production C++ lexical tokens before preprocessing, ignoring layout and comments."""
import argparse
import io
import re
import subprocess
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ("include", "src", "lib")
SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".inl", ".def", ".inc", ".s", ".asm"}

# Count all feature branches. Keep strings and character literals intact.
TOKEN = re.compile(
    r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|"""
    r"""[A-Za-z_]\w*|[0-9]\w*(?:\.\d+)?|<<=|>>=|\.\.\.|::|->|<<|>>|\+\+|--|&&|\|\||[+\-*/%&|^!=<>]=|##|\S""",
    re.S,
)


def count(data):
    text = data.decode("utf-8-sig").replace("\r\n", "\n").replace("\\\n", "")
    return sum(not match[0].startswith(("//", "/*")) for match in TOKEN.finditer(text))


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def measure(base):
    commit = git("rev-parse", "--verify", "--end-of-options", base + "^{commit}").decode().strip()
    archive = git("archive", "--format=zip", commit, "--", *SOURCES)
    paths = git("ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", *SOURCES)
    current = set(paths.decode().split("\0"))
    with zipfile.ZipFile(io.BytesIO(archive)) as old:
        original = set(old.namelist())
        for name in sorted(original | current):
            path = ROOT / name
            if path.suffix.lower() in SUFFIXES:
                before = count(old.read(name)) if name in original else 0
                after = count(path.read_bytes()) if name in current and path.is_file() else 0
                yield name, before, after


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", help="Git revision for comparison with the working tree")
    parser.add_argument("--files", action="store_true")
    args = parser.parse_args()
    rows = list(measure(args.base))
    if args.files:
        for name, before, after in rows:
            if before != after:
                print(f"{before:6} {after:6} {after - before:+6}  {name}")
    total = sum(row[1] for row in rows)
    now = sum(row[2] for row in rows)
    print(f"{total} -> {now} tokens, reduction {(total - now) / total:.2%}")
