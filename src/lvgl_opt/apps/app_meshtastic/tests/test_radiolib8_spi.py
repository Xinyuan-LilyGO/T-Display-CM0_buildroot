#!/usr/bin/env python3
"""Reproduce the upstream stream error bug and validate the bundled fix."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("radiolib", type=Path)
    parser.add_argument("--zig", type=Path, required=True)
    args = parser.parse_args()
    tests = Path(__file__).parent
    source = args.radiolib.resolve() / "src"
    fixed = tests.parent / "packaging/meshtasticd-radiolib8/files/radiolib/src/Module.cpp"
    with tempfile.TemporaryDirectory(prefix="radiolib8-spi-") as tmp:
        for static in (0, 1):
            for label, module in [("original", source / "Module.cpp"), ("fixed", fixed)]:
                exe = Path(tmp) / (label + str(static) + ".exe")
                subprocess.run([str(args.zig), "c++", "-std=c++20", "-I" + str(source),
                                "-DRADIOLIB_STATIC_ONLY=" + str(static),
                                str(tests / "radiolib8_spi_fixture.cpp"), str(module), str(source / "Hal.cpp"),
                                "-o", str(exe)], check=True)
                result = subprocess.run([str(exe)], timeout=10)
                assert result.returncode == (1 if label == "original" else 0), (label, static, result.returncode)
        print("Upstream bug reproduced; patched dynamic/static buffer variants PASS")


if __name__ == "__main__":
    main()
