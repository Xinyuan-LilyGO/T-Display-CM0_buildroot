#!/usr/bin/env python3
"""Run the patched firmware's actual isChannelActive method against a fake radio.

Guards the GPIO-low hang and accidental TX after CAD failure. This is a focused
control-flow test, not a complete meshtasticd build or a radio hardware test.
Uses the supplied firmware tree's Throttle/UptimeClock headers and CAD method.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile


def extract_method(source: str) -> str:
    signature = "template <typename T> bool LR20x0Interface<T>::isChannelActive()"
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--zig", type=Path, required=True)
    parser.add_argument("--build-dir", type=Path)
    args = parser.parse_args()
    source = (args.firmware / "src/mesh/LR20x0Interface.cpp").read_text(encoding="utf-8")
    header = (args.firmware / "src/mesh/LR20x0Interface.h").read_text(encoding="utf-8")
    field = next(line.strip() for line in header.splitlines() if "uint32_t cadRetryAfterMs" in line)
    fixture = Path(__file__).with_name("daemon_cad_fixture.cpp.in").read_text(encoding="utf-8")
    fixture = fixture.replace("@CAD_METHOD@", extract_method(source)).replace("@CAD_FIELD@", field)
    build = args.build_dir or Path(tempfile.mkdtemp(prefix="meshtastic-cad-test-"))
    build.mkdir(parents=True, exist_ok=True)
    cpp = build / "daemon_cad_test.cpp"
    cpp.write_text(fixture, encoding="utf-8")
    common = [str(args.zig), "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
              "-I" + str(args.firmware / "src"), "-I" + str(args.firmware / "src/mesh"), str(cpp)]
    for host in (1, 0):
        exe = build / f"daemon_cad_{host}.exe"
        subprocess.run(common + [f"-DARCH_PORTDUINO={host}", "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=10)
    subprocess.run(common + ["-DARCH_PORTDUINO=1", "-target", "arm-linux-musleabihf",
                             "-c", "-o", str(build / "daemon_cad_arm.o")], check=True)
    print("ARM compile check: PASS (isolated CAD method; full daemon not built)")


if __name__ == "__main__":
    main()
