#!/usr/bin/env python3
"""Install the pinned LR2021 RadioLib 8 migration; refuse unknown source edits."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile


def normalized(data):
    return data.replace(b"\r\n", b"\n")


def digest(data):
    return hashlib.sha256(normalized(data)).hexdigest()


def within(root, relative):
    path = (root / relative).resolve()
    if path == root or root not in path.parents:
        raise ValueError("Path leaves source directory: " + relative)
    return path


def atomic_write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix=path.name + ".", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
        if path.exists():
            os.chmod(temporary, path.stat().st_mode)
        else:
            os.chmod(temporary, 0o644)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def plan_file(root, relative, data, expected):
    target = within(root, relative)
    old = target.read_bytes() if target.exists() else None
    if old is not None and normalized(old) == normalized(data):
        return None
    actual = digest(old) if old is not None else None
    if actual not in expected:
        raise ValueError("Unknown or modified source; nothing changed: " + str(target))
    backup = target.with_name(target.name + ".before-radiolib8")
    if old is not None and backup.exists() and backup.read_bytes() != old:
        backup = target.with_name(target.name + ".before-radiolib8." + hashlib.sha256(old).hexdigest())
        if backup.exists() and backup.read_bytes() != old:
            raise ValueError("Backup conflict; nothing changed: " + str(backup))
    if old is not None and b"\r\n" in old:
        data = normalized(data).replace(b"\n", b"\r\n")
    return target, old, data, backup


def apply_plan(plan, check):
    if check:
        print("CHECK OK: %d file(s) would change; no files written" % len(plan))
        return
    applied = []
    try:
        for target, old, data, backup in plan:
            if old is not None and not backup.exists():
                with backup.open("xb") as stream:
                    stream.write(old)
            atomic_write(target, data)
            applied.append((target, old))
            print("Updated:", target)
    except Exception:
        for target, old in reversed(applied):
            if old is None:
                target.unlink()
            else:
                atomic_write(target, old)
        raise
    print("OK: %d file(s) updated; existing files backed up" % len(applied))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--firmware", type=Path, default=Path.cwd())
    parser.add_argument("--framework", type=Path)
    parser.add_argument("--framework-only", action="store_true")
    parser.add_argument("--radiolib", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    bundle = Path(__file__).resolve().parent
    manifest = json.loads((bundle / "manifest.json").read_text(encoding="utf-8"))
    if args.radiolib is not None and args.framework_only:
        parser.error("Select --radiolib or --framework-only, not both")
    group = "radiolib" if args.radiolib is not None else ("framework" if args.framework_only else "firmware")
    if args.framework_only and args.framework is None:
        parser.error("--framework-only requires --framework")
    root = (args.radiolib if args.radiolib is not None else
            (args.framework if args.framework_only else args.firmware)).resolve()
    if not root.is_dir():
        raise ValueError("Source directory does not exist: " + str(root))
    if group == "firmware":
        version = root / "version.properties"
        if not version.exists() or digest(version.read_bytes()) != manifest["version_properties_sha256"]:
            raise ValueError("Expected firmware v2.8.2.d5f1619; nothing changed")
    plan = []
    for record in manifest[group]:
        payload = within(bundle, "files/" + group + "/" + record["path"]).read_bytes()
        if digest(payload) != record["sha256"]:
            raise ValueError("Damaged migration payload: " + record["path"])
        entry = plan_file(root, record["path"], payload, record["accept"])
        if entry:
            plan.append(entry)
    if group == "firmware":
        support_files = [bundle / "apply.py", bundle / "manifest.json"]
        support_files.extend(sorted((bundle / "files/framework").rglob("*")))
        support_files.extend(sorted((bundle / "files/radiolib").rglob("*")))
        for source in support_files:
            if source.is_file():
                relative = "bin/radiolib8-support/" + source.relative_to(bundle).as_posix()
                accepted = [None] + manifest.get("support_accept", {}).get(source.relative_to(bundle).as_posix(), [])
                entry = plan_file(root, relative, source.read_bytes(), accepted)
                if entry:
                    plan.append(entry)
    apply_plan(plan, args.check)
    if group == "firmware":
        print("Target: pio run -e buildroot-radiolib8")
        print("Portduino GPIO/SPI and RadioLib stream error fixes are checked before compilation.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError) as error:
        print("ERROR:", error, file=sys.stderr)
        sys.exit(1)
