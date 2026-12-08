#!/usr/bin/env python3
"""Regression-check actual Portduino GPIO ownership methods, without a board."""
import argparse
import importlib.util
from pathlib import Path
import subprocess
import tempfile


def methods(source):
    signatures = [
        "gpiod_line *LinuxGPIOPin::getLine(const char *chipLabel, const char *linuxPinName)",
        "gpiod_line *LinuxGPIOPin::getLine(const char *chipLabel, const int linuxPinNum)",
        "LinuxGPIOPin::LinuxGPIOPin(pin_size_t n, const char *chipLabel,\n                           const char *linuxPinName,",
        "LinuxGPIOPin::LinuxGPIOPin(pin_size_t n, const char *chipLabel,\n                           const int linuxPinNum,",
        "LinuxGPIOPin::~LinuxGPIOPin()",
    ]
    output = []
    for signature in signatures:
        start = source.index(signature)
        pos = source.index("{", start) + 1
        depth = 1
        while depth:
            depth += (source[pos] == "{") - (source[pos] == "}")
            pos += 1
        output.append(source[start:pos])
    return "\n\n".join(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="original pinned LinuxGPIOPin.cpp")
    parser.add_argument("--zig", type=Path, required=True)
    args = parser.parse_args()
    script = Path(__file__).resolve().parents[1] / "packaging/apply-portduino-gpio-fix.py"
    spec = importlib.util.spec_from_file_location("gpio_fix", script)
    fix = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fix)
    original = args.source.read_text(encoding="utf-8")
    assert fix.digest(original) == fix.BASE_SHA256
    fixed = original.replace(fix.OLD, fix.NEW)
    assert fix.digest(fixed) == fix.FIXED_SHA256
    fixture = Path(__file__).with_name("portduino_gpio_fixture.cpp.in").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="portduino-gpio-test-") as temporary:
        build = Path(temporary)
        for label, source in [("original", original), ("fixed", fixed)]:
            cpp = build / (label + ".cpp")
            cpp.write_text(fixture.replace("@METHODS@", methods(source)), encoding="utf-8")
            for version in (1, 2):
                exe = build / (label + str(version) + ".exe")
                subprocess.run([str(args.zig), "c++", "-std=c++17", "-DGPIOD_V=" + str(version),
                                str(cpp), "-o", str(exe)], check=True)
                result = subprocess.run([str(exe)], timeout=10)
                expected = 1 if label == "original" and version == 2 else 0
                assert result.returncode == expected, (label, version, result.returncode)
        # Application safety: exact backup, no writes on --check or mismatch,
        # idempotence, CRLF preservation, and parity with the standard patch.
        for ending in ("\n", "\r\n"):
            root = build / ("lf" if ending == "\n" else "crlf")
            target = root / fix.RELATIVE_SOURCE
            target.parent.mkdir(parents=True)
            data = original.replace("\n", ending).encode()
            target.write_bytes(data)
            fix.apply(target, True)
            assert target.read_bytes() == data
            assert not target.with_name(target.name + ".before-gpio-lifetime-fix").exists()
            fix.apply(target)
            expected_data = fixed.replace("\n", ending).encode()
            assert target.read_bytes() == expected_data
            assert target.with_name(target.name + ".before-gpio-lifetime-fix").read_bytes() == data
            fix.apply(target)
            assert target.read_bytes() == expected_data
        target.write_text(original + "\n// unrelated edit\n", encoding="utf-8")
        before = target.read_bytes()
        try:
            fix.apply(target)
            raise AssertionError("Modified source was not rejected")
        except ValueError:
            assert target.read_bytes() == before
        target.write_text(original, encoding="utf-8", newline="\n")
        backup = target.with_name(target.name + ".before-gpio-lifetime-fix")
        backup.write_bytes(b"unrelated existing backup")
        try:
            fix.apply(target)
            raise AssertionError("Conflicting backup was not rejected")
        except ValueError:
            assert target.read_text() == original
            assert backup.read_bytes() == b"unrelated existing backup"
        parity = build / "patch-parity"
        source = parity / fix.RELATIVE_SOURCE
        source.parent.mkdir(parents=True)
        source.write_text(original, encoding="utf-8", newline="\n")
        patch = script.with_name("portduino-gpio-lifetime.patch")
        subprocess.run(["git", "apply", "--check", str(patch)], cwd=parity, check=True)
        subprocess.run(["git", "apply", str(patch)], cwd=parity, check=True)
        assert source.read_text() == fixed
        print("PASS: original v2 reproduced; fixed v1/v2; installer protections; patch parity")


if __name__ == "__main__":
    main()
