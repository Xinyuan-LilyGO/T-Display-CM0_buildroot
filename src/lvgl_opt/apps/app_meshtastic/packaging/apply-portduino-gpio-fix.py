#!/usr/bin/env python3
"""Apply the GPIO lifetime fix to the pinned PlatformIO Portduino package.

Run from the firmware directory. --framework accepts an explicit package root
when PlatformIO uses a custom installation. No dependency downloads or builds.
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import sys
import tempfile


RELATIVE_SOURCE = Path("cores/portduino/linux/gpio/LinuxGPIOPin.cpp")
BASE_SHA256 = "2b4f1c655e4896c656c131af62dce82608764cd4822f4b1442f7cc39ce156e89"
FIXED_SHA256 = "afaae0e97afdb70465a5983cdbfee9ce393707aa31490dc4d689cab42a1ff5ea"
OLD = "\tgpiod_line_settings_free(settings);\n\tgpiod_chip_close(chip);\n\treturn line;"
NEW = ("\tgpiod_line_settings_free(settings);\n"
       "\t// Keep chip owned by LinuxGPIOPin; its destructor closes it once.\n"
       "\treturn line;")


def digest(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def find_source(explicit):
    if explicit:
        source = explicit.expanduser().resolve() / RELATIVE_SOURCE
        if not source.is_file():
            raise ValueError("Portduino source not found: " + str(source))
        return source
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", str(Path.home() / ".platformio")))
    roots = [core.expanduser() / "packages", Path.cwd() / ".pio" / "packages"]
    if os.environ.get("PLATFORMIO_PACKAGES_DIR"):
        roots = [Path(os.environ["PLATFORMIO_PACKAGES_DIR"]).expanduser()]
    sources = set()
    for root in roots:
        for package in root.glob("framework-portduino*"):
            source = package / RELATIVE_SOURCE
            if source.is_file():
                sources.add(source.resolve())
    if len(sources) != 1:
        listing = "\n".join("  " + str(p.parent.parent.parent.parent.parent) for p in sorted(sources))
        raise ValueError("Expected one Portduino package, found %d.\n%s\n"
                         "Use --framework /path/to/active/framework-portduino. "
                         "For a custom platformio.ini packages_dir, pass that package explicitly."
                         % (len(sources), listing))
    return sources.pop()


def apply(source, check_only=False):
    original_bytes = source.read_bytes()
    original = original_bytes.decode("utf-8").replace("\r\n", "\n")
    checksum = digest(original)
    print("Source:", source)
    if checksum == FIXED_SHA256:
        print("Already patched. No changes made.")
        return
    if checksum != BASE_SHA256:
        raise ValueError("Source differs from pinned framework-portduino "
                         "0fdf803bc0b4e5977891a8e07b44b659d9c205b5. No changes made.")
    if original.count(OLD) != 2:
        raise ValueError("Expected both GPIO v2 ownership sites. No changes made.")
    fixed = original.replace(OLD, NEW)
    if digest(fixed) != FIXED_SHA256:
        raise ValueError("Patched source checksum mismatch. No changes made.")
    if check_only:
        print("Compatible: both GPIO v2 ownership sites can be fixed.")
        return
    backup = source.with_name(source.name + ".before-gpio-lifetime-fix")
    if backup.exists():
        if backup.read_bytes() != original_bytes:
            raise ValueError("Existing backup differs; preserving it and the source: " + str(backup))
    else:
        with backup.open("xb") as saved:
            saved.write(original_bytes)
        shutil.copystat(source, backup)
    # Preserve the source's newline convention and permissions. Replace only
    # after the complete new file is written; a failed write leaves it intact.
    output = fixed.replace("\n", "\r\n") if b"\r\n" in original_bytes else fixed
    descriptor, name = tempfile.mkstemp(prefix=source.name + ".", dir=source.parent)
    temporary = Path(name)
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(output.encode("utf-8"))
        shutil.copymode(source, temporary)
        os.replace(temporary, source)
    finally:
        if temporary.exists():
            temporary.unlink()
    print("Applied GPIO lifetime fix (2 sites). Backup:", backup)
    print("Keep the existing CAD timeout patch. Clean and rebuild meshtasticd.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--framework", type=Path)
    parser.add_argument("--check", action="store_true", help="check compatibility without writing")
    args = parser.parse_args()
    try:
        apply(find_source(args.framework), args.check)
    except (OSError, UnicodeError, ValueError) as error:
        print("ERROR:", error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
