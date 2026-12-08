"""TCP fixtures for automatic DM key preflight; no manual-refresh calls by the client."""
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path
from test_backend_tcp import number, message, frame, decode, recv_frame

SELF, PEER = 0x12345678, 0x87654321

def user(key=False):
    return message(2, b"Same name") + message(3, b"SAME") + (message(8, bytes([0x42]) * 32) if key else b"")

def node(node_id, key=False):
    return message(4, number(1, node_id) + message(2, user(key)))

def serve(listener, scenario, errors):
    try:
        pings = reads = 0
        published = scenario == "keys_known"
        delivered = []
        connection, _ = listener.accept()
        with connection:
            connection.settimeout(20)
            while True:
                request = recv_frame(connection)
                if request is None:
                    break
                if 3 in request:
                    nonce = request[3]
                    if nonce == 69421:
                        reads += 1
                        # Airborne NodeInfo alone is not authoritative: the first read after
                        # its arrival deliberately lacks the key (e.g. daemon policy rejected it).
                        published = scenario == "keys_local" or (pings > 0 and reads >= 3 and scenario in ("keys_delayed", "keys_multi"))
                        records = [node(SELF, True), node(PEER, published)]
                        if scenario == "keys_multi":
                            records.append(node(PEER + 1, published))
                        records.append(number(7, nonce))
                    else:
                        records = [node(SELF, True), message(3, number(1, SELF)),
                                   message(5, message(1, b"")),
                                   message(5, message(6, number(1, 1) + number(7, 4) + number(8, 3) + number(9, 1))),
                                   message(10, number(1, 3) + message(2, message(2, b"\x01")) + number(3, 1)),
                                   node(PEER, published), number(7, nonce)]
                    connection.sendall(b"".join(frame(record) for record in records))
                elif 7 in request:
                    assert decode(request[7]) == {1: 1}
                    pings += 1
                    assert pings == 1, "A burst of private messages must share one limited broadcast"
                    if scenario == "keys_disconnect":
                        break
                    if scenario == "keys_timeout":
                        connection.sendall(frame(message(6, message(1, b"Key request observed"))))
                    else:
                        data = number(1, 4) + message(2, user(True))
                        packet = b"\x0d" + struct.pack("<I", PEER) + b"\x15" + struct.pack("<I", 0xffffffff) + message(4, data)
                        connection.sendall(frame(message(2, packet)))
                elif 1 in request:
                    packet = decode(request[1])
                    data = decode(packet[4])
                    assert data[1] == 1, "Preflight must use the daemon's existing NodeInfo trigger, not invented packets"
                    destination = int.from_bytes(packet[2], "little")
                    packet_id = int.from_bytes(packet[6], "little")
                    assert packet_id and packet_id not in [item[1] for item in delivered]
                    if destination != 0xffffffff:
                        assert published, "Private text sent before authoritative key readback"
                        assert scenario not in ("keys_timeout", "keys_disconnect")
                        assert packet[10] == 1
                    delivered.append((destination, packet_id))
                    connection.sendall(frame(message(11, number(4, packet_id))))
                else:
                    raise AssertionError(request)
        expected = [0xffffffff]
        if scenario not in ("keys_timeout", "keys_disconnect"):
            expected.append(PEER)
            if scenario == "keys_multi": expected.append(PEER + 1)
        assert [item[0] for item in delivered] == expected, delivered
        assert pings == (0 if scenario in ("keys_known", "keys_local") else 1)
        if scenario == "keys_known": assert reads == 0
        if scenario == "keys_local": assert reads == 1
    except Exception as error:
        errors.append(error)

executable = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(prefix="mesh-keys-") as directory:
    for scenario in sys.argv[2:] or ("keys_known", "keys_local", "keys_delayed", "keys_multi", "keys_timeout", "keys_disconnect"):
        env = os.environ.copy()
        env["MESHTASTIC_APP_CONFIG"] = str(Path(directory) / scenario / "app.conf")
        errors = []
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0)); listener.listen(1); listener.settimeout(20)
            worker = threading.Thread(target=serve, args=(listener, scenario, errors), daemon=True)
            worker.start()
            result = subprocess.run([executable, str(listener.getsockname()[1]), scenario], env=env, timeout=25)
            worker.join(2)
            assert not worker.is_alive(), f"Mock still running: {scenario}"
            if errors: raise errors[0]
            result.check_returncode()
        print(f"PASS {scenario}")
