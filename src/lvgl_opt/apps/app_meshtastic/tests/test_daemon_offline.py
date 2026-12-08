#!/usr/bin/env python3
"""Exercise the real WiFiClient/PhoneAPI/ServerAPI methods across TCP EOF.

Uses real loopback sockets, production queue headers, and extracted production
methods. Only unrelated device/configuration services are stubbed. Pins the
offline-message loss caused by clearing EOF and by dequeueing before checking
the closed transport; this is not a full daemon or RF integration test.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


def method(source, signature):
    start = source.index(signature)
    pos = source.index("{", start)
    depth = 1
    end = pos + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("wifi", type=Path)
    parser.add_argument("--zig", type=Path, required=True)
    parser.add_argument("--original", action="store_true", help="Require the original bug to reproduce")
    args = parser.parse_args()
    bundle = Path(__file__).resolve().parents[1] / "packaging/meshtasticd-radiolib8/files"
    fw = args.firmware if args.original else bundle / "firmware"
    wifi = args.wifi if args.original else bundle / "framework/libraries/WiFi"
    client = (wifi / "src/WiFiClient.cpp").read_text()
    phone = (fw / "src/mesh/PhoneAPI.cpp").read_text()
    service = (fw / "src/mesh/MeshService.h").read_text()
    server = (fw / "src/mesh/api/ServerAPI.cpp").read_text()
    stream = (args.firmware / "src/mesh/StreamAPI.cpp").read_text()
    fixture = Path(__file__).with_name("daemon_offline_fixture.cpp.in").read_text()
    bodies = "\n".join(method(client, sig) for sig in (
        "WiFiClient::WiFiClient(int sock)", "int WiFiClient::available()",
        "int WiFiClient::read()", "void WiFiClient::stop()", "uint8_t WiFiClient::connected()"))
    fixture = fixture.replace("@WIFI_METHODS@", bodies)
    fixture = fixture.replace("@RETURN_METHOD@", method(service, "bool returnForPhone(") if not args.original else "")
    fixture = fixture.replace("@CLOSE_METHOD@", method(phone, "void PhoneAPI::close()"))
    fixture = fixture.replace("@CHECK_METHOD@", method(server, "template <typename T> bool ServerAPI<T>::finishPendingFrame()"))
    fixture = fixture.replace("@WRITE_METHOD@", method(stream, "bool StreamAPI::writeStream()"))
    fixture = fixture.replace("@RUN_METHOD@", method(stream, "int32_t StreamAPI::runOncePart()"))
    with tempfile.TemporaryDirectory(prefix="meshtastic-offline-") as tmp:
        root = Path(tmp)
        for name in ("PointerQueue.h", "TypedQueue.h"):
            shutil.copyfile(args.firmware / "src/mesh" / name, root / name)
        shutil.copyfile(args.wifi / "src/PortduinoSocketCompat.h", root / "PortduinoSocketCompat.h")
        (root / "concurrency").mkdir()
        (root / "concurrency/OSThread.h").write_text("#pragma once\nnamespace concurrency { struct OSThread { void setInterval(int) {} }; struct Delay { void interrupt() {} }; inline Delay mainDelay; }\n")
        (root / "freertosinc.h").write_text("#pragma once\nusing TickType_t = unsigned; constexpr unsigned portMAX_DELAY = ~0u;\n")
        source = root / "test.cpp"
        source.write_text(fixture)
        exe = root / "test.exe"
        cmd = [str(args.zig), "c++", "-std=c++17", "-DARCH_PORTDUINO=1", "-I"+str(root), str(source), "-o", str(exe)]
        if __import__('os').name == 'nt':
            cmd.append("-lws2_32")
        subprocess.run(cmd, check=True)
        for case in ("eof", "drain", "prefetch"):
            result = subprocess.run([str(exe), case], capture_output=True, text=True, timeout=15)
            if args.original:
                assert result.returncode == 1, result.stdout + result.stderr
                print("REPRODUCED:", case, result.stderr.strip())
            else:
                assert result.returncode == 0, result.stdout + result.stderr
                print(result.stdout.strip())


if __name__ == "__main__":
    main()
