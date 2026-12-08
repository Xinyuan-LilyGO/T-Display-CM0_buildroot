#!/usr/bin/env python3
"""Check the migration cannot overwrite unknown edits or silently skip dependencies.

Uses original pinned source archives. Checks dry run, idempotence, backups, CRLF,
old CAD/GPIO fix acceptance, and the real pre-build hook with a fake package lookup.
No PlatformIO build or hardware access is performed.
"""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tarfile
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archives", type=Path)
    args = parser.parse_args()
    app = Path(__file__).resolve().parents[1]
    bundle = app / "packaging/meshtasticd-radiolib8"
    manifest = json.loads((bundle / "manifest.json").read_text())

    def source_tree(group, dest, crlf=False):
        wanted = {entry["path"] for entry in manifest[group]} | {"version.properties"}
        with tarfile.open(args.archives / (group + ".tar.gz")) as archive:
            for member in archive.getmembers():
                relative = "/".join(member.name.split("/")[1:])
                if member.isfile() and relative in wanted:
                    path = dest / relative
                    path.parent.mkdir(parents=True, exist_ok=True)
                    data = archive.extractfile(member).read().replace(b"\r\n", b"\n")
                    path.write_bytes(data.replace(b"\n", b"\r\n") if crlf else data)
        # GitHub's framework archive omits the pinned WiFi submodule.
        wifi_path = "libraries/WiFi/src/WiFiClient.cpp"
        if group == "framework" and wifi_path in wanted:
            path = dest / wifi_path
            path.parent.mkdir(parents=True, exist_ok=True)
            data = (args.archives / "deps/wifi/src/WiFiClient.cpp").read_bytes().replace(b"\r\n", b"\n")
            path.write_bytes(data.replace(b"\n", b"\r\n") if crlf else data)

    def snapshot(root):
        return {p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob("*") if p.is_file()}

    def invoke(root, group="firmware", check=False, expected=0):
        command = [sys.executable, str(bundle / "apply.py")]
        command += ["--framework-only", "--framework", str(root)] if group == "framework" else ["--firmware", str(root)]
        if check:
            command.append("--check")
        result = subprocess.run(command, capture_output=True, text=True)
        assert result.returncode == expected, result.stdout + result.stderr

    with tempfile.TemporaryDirectory(prefix="radiolib8-install-") as temp:
        root = Path(temp)
        for ending in (False, True):
            fw = root / ("crlf" if ending else "lf")
            source_tree("firmware", fw, ending)
            before = snapshot(fw)
            invoke(fw, check=True)
            assert snapshot(fw) == before
            invoke(fw)
            after = snapshot(fw)
            invoke(fw)
            assert snapshot(fw) == after
            for entry in manifest["firmware"]:
                data = (fw / entry["path"]).read_bytes()
                assert hashlib.sha256(data.replace(b"\r\n", b"\n")).hexdigest() == entry["sha256"]
                if entry["path"] in before:
                    assert (fw / (entry["path"] + ".before-radiolib8")).read_bytes() == before[entry["path"]]
                    if ending:
                        assert b"\r\n" in data

        conflict = root / "conflict"
        source_tree("firmware", conflict)
        edited = conflict / "src/platform/portduino/USBHal.h"
        edited.write_bytes(edited.read_bytes() + b"\n// unrelated edit\n")
        before = snapshot(conflict)
        invoke(conflict, expected=1)
        assert snapshot(conflict) == before

        patched = root / "previous-cad"
        source_tree("firmware", patched)
        subprocess.run(["git", "apply", str(app / "packaging/meshtasticd-v2.8.2-cad-timeout.patch")], cwd=patched, check=True)
        invoke(patched)

        previous_bundle = args.archives / "bundle-before-stream-fix"
        if previous_bundle.exists():
            upgrade = root / "upgrade"
            source_tree("firmware", upgrade)
            subprocess.run([sys.executable, str(previous_bundle / "apply.py"), "--firmware", str(upgrade)],
                           check=True, capture_output=True)
            invoke(upgrade)
            upgraded = snapshot(upgrade)
            invoke(upgrade)
            assert snapshot(upgrade) == upgraded

        revision_two = args.archives / "bundle-r2-before-dmshell-fix"
        revision_three = args.archives / "bundle-r3-before-glue-fix"
        revision_four = args.archives / "bundle-r4-before-offline-fix"
        upgrade_chains = [[revision_two], [previous_bundle, revision_two], [revision_three],
                          [revision_two, revision_three], [previous_bundle, revision_two, revision_three],
                          [revision_four], [previous_bundle, revision_two, revision_three, revision_four]]
        for index, chain in enumerate(upgrade_chains):
            if all(old_bundle.exists() for old_bundle in chain):
                upgrade = root / ("upgrade-chain-" + str(index))
                source_tree("firmware", upgrade)
                for old_bundle in chain:
                    subprocess.run([sys.executable, str(old_bundle / "apply.py"), "--firmware", str(upgrade)],
                                   check=True, capture_output=True)
                before = snapshot(upgrade)
                invoke(upgrade, check=True)
                assert snapshot(upgrade) == before
                invoke(upgrade)
                after = snapshot(upgrade)
                for name, data in before.items():
                    if ".before-radiolib8" in name:
                        assert after[name] == data
                    elif after[name] != data:
                        assert any(value == data and backup.startswith(name + ".before-radiolib8")
                                   for backup, value in after.items())
                invoke(upgrade)
                assert snapshot(upgrade) == after

                shell = upgrade / "src/modules/DMShell.cpp"
                original = shell.with_name(shell.name + ".before-radiolib8").read_bytes()
                modified_backup = shell.with_name(shell.name + ".before-radiolib8." + hashlib.sha256(original).hexdigest())
                shell.write_bytes(original)
                shell.with_name(shell.name + ".before-radiolib8").write_bytes(b"preserve older backup")
                modified_backup.write_bytes(b"preserve conflicting backup")
                before = snapshot(upgrade)
                invoke(upgrade, expected=1)
                assert snapshot(upgrade) == before

        framework = root / "framework"
        source_tree("framework", framework)
        subprocess.run([sys.executable, str(app / "packaging/apply-portduino-gpio-fix.py"), "--framework", str(framework)],
                       check=True, capture_output=True)
        before = snapshot(framework)
        invoke(framework, group="framework", check=True)
        assert snapshot(framework) == before

        class FakePlatform:
            def get_package_dir(self, name):
                assert name == "framework-portduino"
                return str(framework)

        callbacks = []

        class FakeEnv:
            def PioPlatform(self):
                return FakePlatform()

            def subst(self, name):
                assert name == "$PROJECT_DIR"
                return str(patched)

            def AddBuildMiddleware(self, callback):
                callbacks.append(callback)

        runpy.run_path(str(patched / "bin/radiolib8-dependencies.py"),
                       init_globals={"env": FakeEnv(), "Import": lambda name: None})
        invoke(framework, group="framework")
        for entry in manifest["framework"]:
            assert hashlib.sha256((framework / entry["path"]).read_bytes()).hexdigest() == entry["sha256"]
        if revision_four.exists():
            for crlf in (False, True):
                upgraded_framework = root / ("framework-upgrade-crlf" if crlf else "framework-upgrade-lf")
                source_tree("framework", upgraded_framework, crlf)
                subprocess.run([sys.executable, str(revision_four / "apply.py"), "--framework-only",
                                "--framework", str(upgraded_framework)], check=True, capture_output=True)
                before = snapshot(upgraded_framework)
                invoke(upgraded_framework, group="framework", check=True)
                assert snapshot(upgraded_framework) == before
                invoke(upgraded_framework, group="framework")
                after = snapshot(upgraded_framework)
                for name, data in before.items():
                    if ".before-radiolib8" in name:
                        assert after[name] == data
                invoke(upgraded_framework, group="framework")
                assert snapshot(upgraded_framework) == after
                edited_wifi = upgraded_framework / "libraries/WiFi/src/WiFiClient.cpp"
                edited_wifi.write_bytes(edited_wifi.read_bytes() + b"\n// unrelated edit\n")
                before = snapshot(upgraded_framework)
                invoke(upgraded_framework, group="framework", expected=1)
                assert snapshot(upgraded_framework) == before
        radiolib = root / "RadioLib"
        (radiolib / "src").mkdir(parents=True)
        original_radio = app.parent / "app_lora_radio/third_party/RadioLib"
        shutil.copyfile(original_radio / "src/Module.cpp", radiolib / "src/Module.cpp")
        shutil.copyfile(original_radio / "library.properties", radiolib / "library.properties")

        class FakeNode:
            def srcnode(self):
                return self

            def get_abspath(self):
                return str(radiolib / "src/Module.cpp")

        node = FakeNode()
        assert len(callbacks) == 1
        assert callbacks[0](FakeEnv(), node) is node
        assert callbacks[0](FakeEnv(), node) is node
        for entry in manifest["radiolib"]:
            assert hashlib.sha256((radiolib / entry["path"]).read_bytes()).hexdigest() == entry["sha256"]
        print("Installer: pristine/CAD/GPIO inputs, upgrades, dry run, backups, CRLF, idempotence, edit rejection and hooks PASS")


if __name__ == "__main__":
    main()
