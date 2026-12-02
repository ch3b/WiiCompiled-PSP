"""Compare native exhaust decisions with the supplied WiiCompiled routine."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("translated_source", type=Path,
                        help="generated WiiCompiled shard containing func_8069BAF8")
    parser.add_argument("--intro-input", type=Path,
                        help="optional input TSV from the verified Grand Prix intro trace")
    args = parser.parse_args()

    text = args.translated_source.read_text(encoding="utf-8")
    _, first, after = text.partition('#line 1 "func_8069BAF8.cpp"\n')
    body, last, _ = after.partition('#line 1 "func_8069C040.cpp"\n')
    if not first or not last:
        parser.error("could not find the stock exhaust routine boundaries in the generated shard")

    fixtures = Path(__file__).resolve().parent
    root = fixtures.parents[3]
    with tempfile.TemporaryDirectory(prefix="psp-exhaust-control-") as scratch:
        original = Path(scratch) / "original.cpp"
        executable = Path(scratch) / "compare"
        original.write_text(body, encoding="utf-8")
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++20", "-O2",
            "-I", str(fixtures), "-I", str(root / "runtime/include"),
            "-I", str(root / "projects/psp/native-course"),
            str(original), str(fixtures / "compare.cpp"), "-o", str(executable),
        ], check=True)
        if args.intro_input is None:
            subprocess.run([executable], stdin=subprocess.DEVNULL, check=True)
        else:
            with args.intro_input.open("rb") as intro:
                subprocess.run([executable], stdin=intro, check=True)


if __name__ == "__main__":
    main()
