"""Linux tests: sudo python3 tests/test_network.py.
Real isolated veth/ping; simulated networkd lease files and service status.
No host interfaces or real networkd configuration are changed.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]


def run(*args):
    return subprocess.run(args, check=True, text=True, capture_output=True).stdout


def main():
    if os.geteuid() != 0:
        raise SystemExit("Run as root to create isolated network namespaces")
    for tool in ("cc", "ip", "ping"):
        if not shutil.which(tool):
            raise SystemExit("Missing tool: " + tool)
    tag = uuid.uuid4().hex[:8]
    board, pc = "network-board-" + tag, "network-pc-" + tag
    created = []
    with tempfile.TemporaryDirectory(prefix="network-test-") as temp:
        tmp = Path(temp)
        state = tmp / "netif"
        (state / "leases").mkdir(parents=True)
        probe = tmp / "probe"
        run("cc", "-std=gnu99", "-Wall", "-Wextra", "-Werror",
            '-DNETWORKD_STATE_DIR="' + str(state) + '"',
            "-DNETWORK_DHCP_WAIT_SECONDS=1",
            "-I" + str(ROOT / "src"), str(ROOT / "src/network_backend.c"),
            str(ROOT / "tests/probe.c"), "-o", str(probe))
        service = tmp / "systemctl"
        service.write_text('#!/bin/sh\n[ "$FIXTURE_NETWORKD" = active ]\n')
        service.chmod(0o755)
        # These commands must never be called by the new application.
        for tool in ("ip", "udhcpc", "networkctl"):
            command = tmp / tool
            command.write_text('#!/bin/sh\necho unexpected > "' + str(tmp / "unexpected") + '"\nexit 99\n')
            command.chmod(0o755)
        try:
            for ns in (board, pc):
                run("ip", "netns", "add", ns)
                created.append(ns)
            run("ip", "-n", board, "link", "add", "enu1u1", "type", "veth", "peer", "name", "pc0")
            run("ip", "-n", board, "link", "set", "pc0", "netns", pc)
            for ns, dev, ip in ((board, "enu1u1", "192.168.4.10/24"),
                                (pc, "pc0", "192.168.4.101/24")):
                run("ip", "-n", ns, "link", "set", "lo", "up")
                run("ip", "-n", ns, "link", "set", dev, "up")
                run("ip", "-n", ns, "addr", "add", ip, "dev", dev)
            run("ip", "-n", board, "addr", "add", "192.168.4.30/24", "dev", "enu1u1")
            run("ip", "-n", board, "route", "add", "default", "via", "192.168.4.101", "dev", "enu1u1")
            index = json.loads(run("ip", "-n", board, "-j", "link", "show", "enu1u1"))[0]["ifindex"]
            lease = state / "leases" / str(index)

            def check(expected, target="192.168.4.101", active="active"):
                before = run("ip", "-n", board, "-4", "addr", "show", "enu1u1")
                routes = run("ip", "-n", board, "-4", "route", "show")
                output = run("ip", "netns", "exec", board, "env",
                             "PATH=" + str(tmp) + ":" + os.environ["PATH"],
                             "APP_NETWORK_INTERFACE=enu1u1",
                             "APP_NETWORK_STATIC_ADDRESS=192.168.4.10/24",
                             "APP_NETWORK_PC_ADDRESS=" + target,
                             "FIXTURE_NETWORKD=" + active, str(probe), str(expected))
                assert before == run("ip", "-n", board, "-4", "addr", "show", "enu1u1")
                assert routes == run("ip", "-n", board, "-4", "route", "show")
                assert not (tmp / "unexpected").exists(), "App modified system networking"
                print(output.strip())
                return output

            lease.write_text("ADDRESS=192.168.4.30\nSERVER_ADDRESS=192.168.4.101\n")
            assert "IPv4=192.168.4.30" in check(4)  # Prefer DHCP over .10.
            lease.write_text("ADDRESS=192.168.4.30\n")
            check(5)  # A bare address is not evidence of a DHCP lease.
            lease.write_text("ADDRESS=192.168.4.31\nSERVER_ADDRESS=192.168.4.101\n")
            check(5)  # Stale lease not assigned to this interface.
            lease.unlink()
            check(5)  # Real PC ping via veth.
            # Deterministically publish a matching lease after a real ping,
            # before the parent consumes its success. Must never emit PC PASS.
            ping_wrapper = tmp / "ping"
            ping_wrapper.write_text(
                '#!/bin/sh\n"' + shutil.which("ping") + '" "$@" || exit $?\n'
                "printf 'ADDRESS=192.168.4.30\\nSERVER_ADDRESS=192.168.4.101\\n' > "
                + "'" + str(lease) + "'\n")
            ping_wrapper.chmod(0o755)
            try:
                assert "IPv4=192.168.4.30" in check(4)
            finally:
                ping_wrapper.unlink()
                lease.unlink(missing_ok=True)
            check(6, target="192.168.4.21")  # Unreachable PC must fail.
            check(6, active="inactive")
            check(6, target="192.168.4.10")  # Reject self-ping.
            run("ip", "-n", board, "addr", "del", "192.168.4.10/24", "dev", "enu1u1")
            check(6)  # Other addresses must not substitute for fallback.
            print("All nine network scenarios passed")
        finally:
            for ns in reversed(created):
                subprocess.run(["ip", "netns", "del", ns], check=False)

if __name__ == "__main__":
    main()
