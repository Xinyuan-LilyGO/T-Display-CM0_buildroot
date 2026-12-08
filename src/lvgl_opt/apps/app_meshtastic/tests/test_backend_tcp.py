"""Run a compiled backend_regression executable against a local mock daemon.

Wire fixtures follow meshtastic/firmware v2.8.2.d5f1619 generated protobufs.
Usage: python tests/test_backend_tcp.py /path/to/backend_regression
"""
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path


def varint(value):
    result = bytearray()
    while value >= 128:
        result.append((value & 127) | 128)
        value >>= 7
    result.append(value)
    return bytes(result)


def number(tag, value):
    return varint(tag << 3) + varint(value)


def message(tag, value):
    return varint((tag << 3) | 2) + varint(len(value)) + value


def decode(data):
    offset = 0
    result = {}

    def read_varint():
        nonlocal offset
        value = shift = 0
        while True:
            byte = data[offset]
            offset += 1
            value |= (byte & 127) << shift
            if byte < 128:
                return value
            shift += 7

    while offset < len(data):
        tag = read_varint()
        field, wire = tag >> 3, tag & 7
        if wire == 0:
            value = read_varint()
        elif wire == 2:
            size = read_varint()
            value = data[offset:offset + size]
            offset += size
        elif wire == 5:
            value = data[offset:offset + 4]
            offset += 4
        else:
            raise AssertionError(f"Unexpected wire type {wire}")
        result[field] = value
    return result


def recv_exact(connection, length):
    data = bytearray()
    while len(data) < length:
        part = connection.recv(length - len(data))
        if not part:
            return None
        data.extend(part)
    return bytes(data)


def recv_frame(connection):
    header = recv_exact(connection, 4)
    if header is None:
        return None
    assert header[:2] == b"\x94\xc3"
    length = int.from_bytes(header[2:], "big")
    assert length <= 512
    return decode(recv_exact(connection, length))


def frame(payload):
    return b"\x94\xc3" + len(payload).to_bytes(2, "big") + payload


def serve(listener, scenario, errors, seen_tickets=None):
    try:
        if seen_tickets is None:
            seen_tickets = set()
        node_id = 0x12345678
        # Zero-valued fields intentionally omitted. Preserve unknown-to-UI data.
        lora = number(1, 1) + number(7, 4) + number(8, 3) + number(9, 1) + number(13, 1)
        device = number(4, 17) + message(11, b"UTC0")
        owner = message(2, b"Device") + message(3, b"D001") + number(6, 1)
        if scenario == "first_setup":
            lora = number(1, 1) + number(8, 3) + number(10, 17) + number(13, 1)
            owner = message(2, b"Device") + message(3, b"D001")
        channel = message(2, b"\x01") + number(5, 1) + number(6, 1)
        writes = []
        finished = False
        chat_packets = 0
        node_pings = 0
        node_reads = 0
        config_reads = 0
        while not finished:
            connection, _ = listener.accept()
            with connection:
                connection.settimeout(22)
                while True:
                    request = recv_frame(connection)
                    if request is None:
                        finished = True
                        break
                    if 3 in request:
                        if scenario == "closed":
                            finished = True
                            break
                        nonce = request[3]
                        user_node = number(1, node_id) + message(2, owner)
                        if nonce == 69421:
                            assert scenario in ("node_ping", "node_updates")
                            node_reads += 1
                            short = b"OLD" if scenario == "node_updates" and node_reads == 1 else b"NEW"
                            remote_user = message(2, b"Database name") + message(3, short)
                            remote = number(1, 0x87654321) + message(2, remote_user)
                            connection.sendall(frame(message(4, user_node)) + frame(message(4, remote)) + frame(number(7, nonce)))
                            if scenario == "node_updates":
                                # Live NodeInfo arrives AFTER the list. Its claimed name must not
                                # override the authoritative DB, and bursts must be coalesced.
                                advertised = message(2, b"Airborne name") + message(3, b"NEW") if node_reads == 1 else remote_user
                                payload = number(1, 4) + message(2, advertised)
                                packet = (b"\x0d" + struct.pack("<I", 0x87654321) +
                                          b"\x15" + struct.pack("<I", 0xffffffff) + message(4, payload))
                                connection.sendall(frame(message(2, packet)) * 5)
                            continue
                        config_reads += 1
                        records = [
                            message(4, user_node),  # NodeInfo before MyInfo also works.
                            message(3, number(1, node_id)),
                            message(5, message(2, b"")),  # Unrelated Config.
                            message(5, message(1, device)),
                            message(5, message(6, lora)),
                            # Disabled index 0 must not displace primary index 3.
                            message(10, message(2, b"")),
                            message(10, number(1, 3) + message(2, channel) + number(3, 1)),
                            number(7, nonce + 500),
                            number(7, nonce),
                            message(6, message(1, b"A later daemon log")),
                        ]
                        if scenario == "incomplete":
                            records.remove(message(5, message(1, device)))
                        stream = b"".join(frame(record) for record in records)
                        # Split magic/header/payload, then coalesce remaining frames.
                        for piece in (stream[:1], stream[1:3], stream[3:9], stream[9:]):
                            connection.sendall(piece)
                        continue
                    if 7 in request:
                        assert scenario in ("node_ping", "node_updates") and decode(request[7]) == {1: 1}
                        node_pings += 1
                        continue
                    packet = decode(request[1])
                    if scenario in ("node_ping", "node_updates"):
                        assert decode(packet[4])[2] == b"After refresh" and packet[3] == 3
                        connection.sendall(frame(message(11, number(4, int.from_bytes(packet[6], "little")))))
                        continue
                    if scenario == "routing":
                        data = decode(packet[4])
                        assert data[1] == 1 and int.from_bytes(packet[2], "little") == 0x87654321
                        ticket = int.from_bytes(packet[6], "little")
                        routing = number(1, 5) + message(2, number(3, 39)) + b"\x35" + struct.pack("<I", ticket)
                        nak = (b"\x0d" + struct.pack("<I", node_id) + b"\x15" + struct.pack("<I", node_id) + message(4, routing))
                        queue = frame(message(11, number(4, ticket)))
                        connection.sendall(queue + frame(message(2, nak)) + queue)
                        continue
                    if scenario == "chat":
                        data = decode(packet[4])
                        assert data[1] == 1 and packet[3] == 3 and packet[9] == 3
                        destination = int.from_bytes(packet[2], "little")
                        expected = 0xffffffff if chat_packets == 0 else 0x87654321
                        assert destination == expected
                        # Official Meshtastic uses want_ack for broadcasts too:
                        # the daemon turns this into an implicit ACK when a
                        # relay rebroadcasts the flood, without ACK storms.
                        assert packet[10] == 1
                        ticket = int.from_bytes(packet[6], "little")
                        # The peer keeps duplicate history when the client app restarts.
                        # Reusing 1, 2, ... can elicit an ACK without delivering new text.
                        assert ticket and ticket not in seen_tickets, f"Reused text packet ID {ticket}"
                        seen_tickets.add(ticket)
                        connection.sendall(frame(message(11, number(4, ticket))))
                        chat_packets += 1
                        if destination == 0xffffffff:
                            # The daemon generates the implicit ACK locally after
                            # hearing a rebroadcast. from/to are BOTH our node;
                            # relay_node, not from, identifies the remote relay.
                            routing = number(1, 5) + message(2, number(3, 0)) + b"\x35" + struct.pack("<I", ticket)
                            relay_ack = (b"\x0d" + struct.pack("<I", node_id) +
                                         b"\x15" + struct.pack("<I", node_id) + message(4, routing) + number(19, 0x21))
                            connection.sendall(frame(message(2, relay_ack)))
                        if chat_packets == 2:
                            def text_packet(target, packet_id):
                                payload = number(1, 1) + message(2, b"Reply")
                                # A PKI DM is already decoded by meshtasticd. It keeps
                                # pki_encrypted metadata and uses channel zero.
                                private = target != 0xffffffff
                                return (b"\x0d" + struct.pack("<I", 0x87654321) +
                                        b"\x15" + struct.pack("<I", target) + number(3, 0 if private else 3) +
                                        message(4, payload) + b"\x35" + struct.pack("<I", packet_id) +
                                        (message(16, bytes(range(32))) + number(17, 1) if private else b""))
                            connection.sendall(frame(message(2, text_packet(0xffffffff, 500))) +
                                               frame(message(2, text_packet(node_id, 501))))
                        continue
                    assert int.from_bytes(packet[2], "little") == node_id
                    data = decode(packet[4])
                    assert data[1] == 6  # ADMIN_APP
                    admin = decode(data[2])
                    writes.extend(admin)
                    assert scenario != "noop", "No-op Apply sent a configuration write"
                    if 33 in admin:
                        ch = decode(admin[33])
                        assert ch[1] == 3 and ch[3] == 1
                        settings = decode(ch[2])
                        assert settings[5] == 1 and settings[6] == 1
                        assert settings[3] == b"Test"
                        if scenario != "reject":
                            channel = ch[2]
                    if 32 in admin:
                        user = decode(admin[32])
                        assert user[6] == 1  # Licensed mode must survive name edits.
                        owner = admin[32]
                    if 34 in admin:
                        config = decode(admin[34])
                        if 1 in config:
                            dev = decode(config[1])
                            assert dev[1] == 2 and dev[4] == 17 and dev[11] == b"UTC0"
                            device = config[1]
                        if 6 in config:
                            radio = decode(config[6])
                            assert radio[7] == (5 if scenario == "first_setup" else 3) and radio[13] == 1
                            lora = config[6]
                            if scenario == "first_setup":
                                assert radio[9] == 0 and radio[10] == 17
                                lora = number(1, 1) + number(7, 5) + number(8, 3) + number(9, 1) + number(10, 13) + number(13, 1)
                                node_id += 1
                            # Reboot changes NodeNum and closes TCP. Reconnect must verify.
                            if scenario == "reboot":
                                node_id += 1
                                break
        if scenario in ("node_ping", "node_updates"):
            assert node_pings == 1 and config_reads == 1
            assert node_reads == (2 if scenario == "node_updates" else 1), node_reads
        if scenario in ("channel", "reject"):
            assert writes == [33], writes
        elif scenario == "lora_no_reboot":
            assert writes == [33, 34], writes
        elif scenario == "reboot":
            assert writes == [34, 33, 32, 34], writes
        elif scenario == "first_setup":
            assert writes == [34], writes
        else:
            assert writes == [], writes
    except Exception as error:
        errors.append(error)


def main():
    executable = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="mesh-regression-") as directory:
        env = os.environ.copy()
        env["MESHTASTIC_APP_CONFIG"] = str(Path(directory) / "cache" / "app.conf")
        subprocess.run([executable], env=env, check=True, timeout=15)
        for scenario in sys.argv[2:] or ("noop", "channel", "reject", "reboot", "lora_no_reboot", "first_setup", "chat", "restart_chat", "routing", "node_ping", "node_updates", "closed", "incomplete"):
            seen_tickets = set()
            wire_scenario = "chat" if scenario == "restart_chat" else scenario
            for launch in range(3 if scenario == "restart_chat" else 1):
                errors = []
                with socket.socket() as listener:
                    listener.bind(("127.0.0.1", 0))
                    listener.listen(2)
                    listener.settimeout(25)
                    thread = threading.Thread(target=serve, args=(listener, wire_scenario, errors, seen_tickets), daemon=True)
                    thread.start()
                    result = subprocess.run([executable, str(listener.getsockname()[1]), wire_scenario],
                                            env=env, timeout=25)
                    thread.join(2)
                    assert not thread.is_alive(), f"Mock daemon still running for {scenario} launch {launch}"
                    if errors:
                        raise errors[0]
                    result.check_returncode()
            print(f"PASS {scenario}")


if __name__ == "__main__":
    main()
