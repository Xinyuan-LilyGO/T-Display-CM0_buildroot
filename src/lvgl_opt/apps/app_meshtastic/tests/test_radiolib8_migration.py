#!/usr/bin/env python3
"""Exercise the migration with real RadioLib 8 types and the actual daemon CAD method.

No radio hardware is accessed. The CAD fixture replaces the clock and radio calls;
the production method and RadioLib enums/structs are used unchanged. ARM compilation
of full production translation units is a separate validation step.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

from test_daemon_cad import extract_method


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("radiolib", type=Path)
    parser.add_argument("--zig", required=True, type=Path)
    args = parser.parse_args()
    tests = Path(__file__).parent
    source = (args.firmware / "src/mesh/LR20x0Interface.cpp").read_text()
    header = (args.firmware / "src/mesh/LR20x0Interface.h").read_text()
    field = next(line.strip() for line in header.splitlines() if "uint32_t cadRetryAfterMs" in line)
    fixture = (tests / "daemon_cad_fixture.cpp.in").read_text()
    begin = fixture.index("constexpr int16_t RADIOLIB_ERR_NONE")
    end = fixture.index('const char *radioLibErr')
    fixture = fixture[:begin] + '''#include <RadioLib.h>
constexpr uint32_t meshtastic_Constants_DATA_PAYLOAD_LEN = 233;
struct PacketHeader { uint8_t bytes[16]; };
''' + fixture[end:]
    fixture = fixture.replace('logs.find("IRQ=0x10")', 'logs.find("IRQ=0x100000")')
    fixture = fixture.replace("int16_t startChannelScan(const ChannelScanConfig_t &) {", """int16_t startChannelScan(const ChannelScanConfig_t &cfg) {
        assert(cfg.cad.symNum == 4 && cfg.cad.detPeak == 60);
        assert(cfg.cad.rxTimeout == 100000 && cfg.cad.rxSymbols == 0);
        assert(cfg.cad.exitMode == 1);
        assert((cfg.cad.irqFlags & RADIOLIB_IRQ_CAD_DEFAULT_FLAGS) == RADIOLIB_IRQ_CAD_DEFAULT_FLAGS);
        assert(cfg.cad.irqMask == RADIOLIB_IRQ_CAD_DEFAULT_MASK);""")
    fixture = fixture.replace("@CAD_METHOD@", extract_method(source)).replace("@CAD_FIELD@", field)
    common = [str(args.zig), "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
              "-DARCH_PORTDUINO=1", "-DMESHTASTIC_RADIOLIB8_LR2021=1",
              "-I" + str(args.radiolib / "src"), "-I" + str(args.firmware / "src"),
              "-I" + str(args.firmware / "src/mesh")]
    with tempfile.TemporaryDirectory(prefix="radiolib8-tests-") as tmp:
        build = Path(tmp)
        cad = build / "cad.cpp"
        cad.write_text(fixture)
        for name, cpp in [("boundary", tests / "radiolib8_compat_fixture.cpp"), ("cad", cad)]:
            exe = build / (name + ".exe")
            subprocess.run(common + [str(cpp), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    main()
