// Standalone backend regression tests. Build with C++17 and pthreads on Linux,
// or ws2_32 on Windows. Including the backend also exercises its wire parser.
#include "../src/mesh_backend.cpp"
#include <cassert>
#include "../src/chat_state.h"

static void known_key(mesh_backend & backend, uint32_t id, bool present = true, bool licensed = false) {
    Writer user; user.bytes(2, {'K','e','y',' ','p','e','e','r'}); user.bytes(3, {'K','E','Y'});
    if(present) user.bytes(8, std::vector<uint8_t>(32, 0x42));
    if(licensed) user.varint(6, 1);
    Writer node; node.varint(1, id); node.bytes(2, user.data);
    parse_node(node.data.data(), node.data.size(), &backend);
}

static void check_cache() {
    mesh_config_t expected;
    mesh_config_defaults(&expected);
    expected.region = 4;
    expected.frequency_offset = -0.125f;
    expected.override_frequency = 470.12345f;
    expected.channel[0] = expected.key[0] = 0;
    assert(save_persistent_config(expected));
    expected.hops = 2;
    assert(save_persistent_config(expected)); // Atomic replacement on Windows too.
    mesh_config_t restored;
    mesh_config_defaults(&restored);
    load_persistent_config(restored);
    assert(same_saved_config(restored, expected));
    char path[512]; assert(config_file_path(path, sizeof(path)));
    { std::ofstream file(path); file << "version=1\nregion=4\n"; }
    mesh_config_defaults(&restored);
    load_persistent_config(restored);
    assert(restored.region == 0); // A truncated file must not partially restore.
    assert(save_persistent_config(expected));
    { std::ofstream file(path, std::ios::app); file << "port=bogus\n"; }
    load_persistent_config(restored);
    assert(restored.region == 0); // Duplicate/invalid fields are rejected.
    assert(save_persistent_config(expected));
}

static void check_protocol() {
    mesh_config_t config;
    mesh_config_defaults(&config);
    config.region = 4; config.modem_preset = 5; config.power = 20;
    config.role = 5; config.slot = 10; config.tx_enabled = true;
    config.frequency_offset = 0.25f; config.override_frequency = 480;
    // Official proto3 zero-valued LoRa and Device submessages are empty.
    assert(parse_lora_config(nullptr, 0, config));
    assert(parse_device_config(nullptr, 0, config));
    assert(config.region == 0 && config.modem_preset == 0 && config.slot == 0);
    assert(config.power == 0 && config.role == 0 && !config.tx_enabled);
    assert(config.frequency_offset == 0 && config.override_frequency == 0);
    assert(parse_channel_settings(nullptr, 0, config));
    assert(!config.channel[0] && !config.key[0]);
    std::vector<uint8_t> key;
    assert(base64_decode("AQ==", key) && key == std::vector<uint8_t>{1});
    assert(base64_decode("", key));
    assert(!base64_decode("AQ==junk", key));
    assert(!base64_decode("A===", key));
    assert(!base64_decode("AR==", key));

    mesh_backend backend;
    mesh_config_defaults(&backend.config);
    auto nonce = begin_config_sync_locked(&backend);
    // Position config alone must never count as received LoRa/Device config.
    const uint8_t position[] = {0x12, 0};
    parse_config(position, sizeof(position), &backend);
    assert(!backend.lora_seen && !backend.device_seen);
    const uint8_t malformed_lora[] = {0x32, 0, 0xff};
    parse_config(malformed_lora, sizeof(malformed_lora), &backend);
    assert(!backend.lora_seen);
    // Completion from an earlier request cannot finish this request.
    Writer complete; complete.varint(7, nonce + 1);
    parse_from_radio(complete.data.data(), complete.data.size(), &backend);
    assert(!backend.config_complete_seen);
    backend.apply_pending = true;
    backend.apply_deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    check_apply_timeout_locked(&backend);
    assert(!backend.apply_pending && backend.state.config_status == MESH_CONFIG_UNCONFIRMED);
    backend.state.active = true;
    backend.apply_pending = true;
    backend.state.config_status = MESH_CONFIG_VERIFYING;
    mesh_backend_stop(&backend);
    assert(!backend.apply_pending && backend.state.config_status == MESH_CONFIG_UNCONFIRMED);

    backend.channel_proto = {0x28, 1, 0x30, 1}; // Preserve MQTT uplink/downlink.
    backend.primary_channel = 3;
    auto set_channel = admin_set_channel(&backend, backend.config);
    Reader admin{set_channel.data(), set_channel.size()};
    uint32_t field; uint8_t wire; const uint8_t * bytes; size_t length;
    assert(admin.field(field, wire) && field == 33 && wire == 2 && admin.bytes(bytes, length));
    Reader channel{bytes, length}; uint64_t index;
    assert(channel.field(field, wire) && field == 1 && channel.varint(index) && index == 3);
    assert(channel.field(field, wire) && field == 2 && channel.bytes(bytes, length));
    assert(length >= 4 && memcmp(bytes, backend.channel_proto.data(), 4) == 0);
    assert(frame({0x18, 1}) == (std::vector<uint8_t>{0x94, 0xc3, 0, 2, 0x18, 1}));
}

static void check_node_metadata() {
    mesh_backend backend;
    backend.state.self = 0xf602b3b0;
    Writer user;
    const char * name = "Meshtastic 3b6e";
    user.bytes(2, reinterpret_cast<const uint8_t *>(name), strlen(name));
    Writer remote;
    remote.varint(1, 0xaf903b6e);
    remote.bytes(2, user.data);
    parse_node(remote.data.data(), remote.data.size(), &backend);
    Writer local;
    local.varint(1, backend.state.self);
    local.bytes(2, user.data);
    parse_node(local.data.data(), local.data.size(), &backend);
    assert(backend.state.node_count == 2);
    assert(backend.state.nodes[0].id != backend.state.nodes[1].id);
    assert(!strcmp(backend.state.nodes[0].name, backend.state.nodes[1].name));
    assert(backend.state.nodes[0].last_heard == 0);
    assert(!backend.state.nodes[0].has_rssi && !backend.state.nodes[0].has_snr);

    // Explicit zero SNR is a valid measurement. A missing measurement is unknown.
    Writer zero_snr = remote;
    zero_snr.fixed32(4, 0);
    parse_node(zero_snr.data.data(), zero_snr.data.size(), &backend);
    assert(backend.state.nodes[0].has_snr && backend.state.nodes[0].snr == 0);
    assert(!backend.state.nodes[0].has_rssi);

    // A non-text radio packet can carry signal data. Zero SNR is omitted by proto3.
    Writer data; data.varint(1, 3);
    Writer packet;
    packet.fixed32(1, 0xaf903b6e);
    packet.fixed32(7, 100);
    packet.varint(12, uint64_t(int64_t(-95)));
    packet.bytes(4, data.data);
    parse_packet(packet.data.data(), packet.data.size(), &backend);
    assert(backend.state.nodes[0].last_heard == 100);
    assert(backend.state.nodes[0].has_rssi && backend.state.nodes[0].rssi == -95);
    assert(backend.state.nodes[0].has_snr && backend.state.nodes[0].snr == 0);
    assert(backend.state.nodes[1].last_heard == 0 && !backend.state.nodes[1].has_rssi);

    remote.fixed32(5, 100);
    parse_node(remote.data.data(), remote.data.size(), &backend);
    assert(backend.state.nodes[0].has_rssi && backend.state.nodes[0].rssi == -95);
    assert(backend.state.nodes[0].has_snr);

    Writer mqtt;
    mqtt.fixed32(1, 0xaf903b6e);
    mqtt.fixed32(7, 101);
    mqtt.varint(14, 1);
    mqtt.bytes(4, data.data);
    parse_packet(mqtt.data.data(), mqtt.data.size(), &backend);
    assert(backend.state.nodes[0].via_mqtt);
    assert(!backend.state.nodes[0].has_rssi && !backend.state.nodes[0].has_snr);
    parse_packet(packet.data.data(), packet.data.size(), &backend);
    assert(backend.state.nodes[0].last_heard == 101 && backend.state.nodes[0].via_mqtt);

    backend.state.message_count = 1;
    backend.state.messages[0].id = 42;
    backend.state.messages[0].delivery = MESH_QUEUED;
    Writer queue; queue.varint(4, 42); // QueueStatus.res defaults to success.
    Writer received; received.bytes(11, queue.data);
    parse_from_radio(received.data.data(), received.data.size(), &backend);
    assert(backend.state.messages[0].delivery == MESH_SENT && backend.state.tx == 1);
    assert(strstr(backend.state.message, "accepted the message"));
    parse_from_radio(received.data.data(), received.data.size(), &backend);
    assert(backend.state.tx == 1);
}

static void check_conversations() {
    mesh_backend backend;
    backend.state.self = 0x12345678;
    backend.state.active = backend.state.config_ready = true;
    backend.primary_channel = backend.state.primary_channel = 3;
    backend.state.channels[3].enabled = true;
    auto receive = [&](uint32_t from, uint32_t to, unsigned channel, uint32_t id) {
        Writer packet;
        packet.fixed32(1, from); packet.fixed32(2, to); packet.varint(3, channel);
        packet.fixed32(6, id); packet.bytes(4, data_message("Hello"));
        parse_packet(packet.data.data(), packet.data.size(), &backend);
    };
    receive(0xa001, kBroadcast, 3, 100);
    receive(0xa001, backend.state.self, 0, 101);
    receive(0xb002, backend.state.self, 0, 102);
    receive(0xa001, kBroadcast, 2, 103);
    receive(0xa001, backend.state.self, 0, 101); // Retransmission, not a new message.
    receive(0xa001, 0xb002, 0, 104); // Another node's private traffic.
    receive(0xa001, 0, 0, 105); // No destination is not a broadcast.
    receive(backend.state.self, kBroadcast, 3, 106); // Outgoing echo.
    assert(backend.state.message_count == 4 && backend.state.rx == 4);
    mesh_chat_t public_chat{}, alice{}, bob{}, second_channel{};
    public_chat.peer = second_channel.peer = kBroadcast;
    public_chat.channel = 3; second_channel.channel = 2;
    alice.peer = 0xa001; bob.peer = 0xb002;
    assert(mesh_chat_unread(&public_chat, &backend.state) == 1);
    assert(mesh_chat_unread(&second_channel, &backend.state) == 1);
    assert(mesh_chat_unread(&alice, &backend.state) == 1);
    assert(mesh_chat_unread(&bob, &backend.state) == 1);
    alice.read_sequence = backend.state.message_sequence;
    assert(mesh_chat_unread(&alice, &backend.state) == 0);
    assert(mesh_chat_unread(&bob, &backend.state) == 1);
    known_key(backend, alice.peer); known_key(backend, bob.peer);
    assert(mesh_backend_send_to(&backend, "Private reply", alice.peer));
    const mesh_message_t & reply = backend.state.messages[4];
    assert(reply.to == alice.peer && reply.channel == 3 && mesh_chat_contains(&alice, &reply));
    assert(!mesh_chat_contains(&public_chat, &reply) && !mesh_chat_contains(&bob, &reply));
    assert(!mesh_backend_send_to(&backend, "Self", backend.state.self));
    assert(!mesh_backend_send_to(&backend, "Zero", 0));
    assert(!mesh_backend_send_on_channel(&backend, "Disabled", kBroadcast, 2));
    assert(mesh_backend_send(&backend, "Public reply"));
    assert(mesh_chat_contains(&public_chat, &backend.state.messages[5]));
    assert(backend.commands[0].destination == alice.peer && backend.commands[0].channel == 3);
    assert(backend.commands[1].destination == kBroadcast && backend.commands[1].channel == 3);
    const uint32_t ticket = reply.id;
    backend.message_deadlines[ticket] = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    check_message_timeouts_locked(&backend);
    assert(backend.state.messages[4].delivery == MESH_UNCONFIRMED);
    assert(backend.message_deadlines.count(ticket) == 0);
    assert(strstr(backend.state.message, "delivery unknown"));
    Writer queue; queue.varint(4, ticket); Writer received; received.bytes(11, queue.data);
    parse_from_radio(received.data.data(), received.data.size(), &backend);
    assert(backend.state.messages[4].delivery == MESH_SENT && backend.state.tx == 1);
    parse_from_radio(received.data.data(), received.data.size(), &backend);
    assert(backend.state.tx == 1);
    // Once history rolls over, recipient and channel must survive the append path.
    backend.state.message_count = MESH_MESSAGES_MAX;
    for(auto & m : backend.state.messages) m.delivery = MESH_SENT;
    assert(mesh_backend_send_to(&backend, "Last private reply", bob.peer));
    assert(mesh_chat_contains(&bob, &backend.state.messages[MESH_MESSAGES_MAX - 1]));
    for(auto & m : backend.state.messages) m.delivery = MESH_QUEUED;
    size_t commands = backend.commands.size();
    assert(!mesh_backend_send(&backend, "No history slot"));
    assert(backend.commands.size() == commands);
}

static void check_routing_receipts() {
    mesh_backend backend;
    const uint32_t self = 0x2d1888e7, peer = 0xb715d37d;
    backend.state.self = self;
    auto outgoing = [&](uint32_t id, uint32_t to = 0xb715d37d) {
        assert(append_message(backend.state, self, 1, "DM", 2, MESH_QUEUED, id, to, 0));
        backend.message_deadlines[id] = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    };
    auto queue = [&](uint32_t id) {
        Writer q; q.varint(4, id); Writer envelope; envelope.bytes(11, q.data);
        parse_from_radio(envelope.data.data(), envelope.data.size(), &backend);
    };
    auto routing = [&](uint32_t from, uint32_t to, uint32_t id, const std::vector<uint8_t> & payload,
                       unsigned proof = 0, unsigned relay = 0) {
        Writer d; d.varint(1, 5); d.bytes(2, payload); d.fixed32(6, id);
        Writer p; p.fixed32(1, from); p.fixed32(2, to); p.bytes(4, d.data); p.varint(23, proof);
        if(relay) p.varint(19, relay);
        Writer envelope; envelope.bytes(2, p.data);
        parse_from_radio(envelope.data.data(), envelope.data.size(), &backend);
    };
    // Wire fixture from the failing private send: Routing.error_reason=39,
    // local source/destination, Data.request_id=original text packet id.
    const std::vector<uint8_t> missing_key = {0x18, 0x27};
    const std::vector<uint8_t> ack = {0x18, 0x00};
    outgoing(3); queue(3);
    assert(backend.state.messages[0].delivery == MESH_SENT);
    routing(self, self, 3, missing_key);
    assert(backend.state.messages[0].delivery == MESH_FAILED);
    assert(backend.state.messages[0].routing_error == 39 && backend.state.error);
    assert(strstr(backend.state.message, "public key missing") && backend.message_deadlines.empty());
    queue(3); // Late queue success must not erase a real NAK.
    assert(backend.state.messages[0].delivery == MESH_FAILED && backend.state.tx == 1);
    outgoing(4); routing(self, self, 4, missing_key); queue(4);
    assert(backend.state.messages[1].delivery == MESH_FAILED && backend.state.tx == 1);
    routing(peer, self, 4, ack); // A known rejection is not revived by a stray ACK.
    assert(backend.state.messages[1].delivery == MESH_FAILED);

    outgoing(5);
    routing(self, self, 5, ack); // Local acceptance/implicit ACK is not peer delivery.
    routing(0x999, self, 5, ack); // Another peer cannot acknowledge this destination.
    routing(peer, 0x999, 5, missing_key);
    routing(peer, self, 999, missing_key);
    routing(peer, self, 5, {}); // Empty/route-discovery/malformed payloads are not ACKs.
    routing(peer, self, 5, {0x0a, 0});
    routing(peer, self, 5, {0x18, 0, 0x0a, 0});
    routing(peer, self, 5, {0x18, 0x80});
    routing(peer, self, 5, ack, 2); // Daemon flagged an invalid receipt proof.
    routing(peer, self, 5, ack, 3);
    assert(backend.state.messages[2].delivery == MESH_QUEUED);
    routing(peer, self, 5, ack, 1);
    assert(backend.state.messages[2].delivery == MESH_ACKNOWLEDGED && backend.state.tx == 2);
    queue(5); routing(peer, self, 5, ack, 1);
    assert(backend.state.messages[2].delivery == MESH_ACKNOWLEDGED && backend.state.tx == 2);
    assert(backend.message_deadlines.empty());
    outgoing(6); queue(6); routing(peer, self, 6, ack); // Standard ACK without proof metadata.
    assert(backend.state.messages[3].delivery == MESH_ACKNOWLEDGED && backend.state.tx == 3);
    routing(self, self, 6, {0x18, 3}); // Delayed timeout must not erase an observed receipt.
    assert(backend.state.messages[3].delivery == MESH_ACKNOWLEDGED);
    outgoing(7, kBroadcast); queue(7);
    assert(backend.state.messages[4].delivery == MESH_SENT && backend.message_deadlines.count(7));
    routing(self, self, 7, ack, 2); // Local origin does not bypass invalid proof checks.
    routing(self, self, 7, {});
    routing(self, self, 7, {0x0a, 0}); // Route discovery is not a successful receipt.
    routing(self, peer, 7, ack);
    routing(self, self, 999, ack);
    assert(backend.state.messages[4].delivery == MESH_SENT && backend.message_deadlines.count(7));
    // v2.8.2.d5f1619 generates this ACK LOCALLY after overhearing a relay:
    // Router::allocForSending keeps from=self; relay_node carries the relay byte.
    routing(self, self, 7, ack, 0, peer & 0xff);
    assert(backend.state.messages[4].delivery == MESH_ACKNOWLEDGED);
    assert(backend.message_deadlines.count(7) == 0 && !backend.state.error);
    assert(strstr(backend.state.message, "Mesh relay acknowledged"));
    const unsigned confirmed_tx = backend.state.tx;
    queue(7); routing(self, self, 7, ack);
    assert(backend.state.messages[4].delivery == MESH_ACKNOWLEDGED && backend.state.tx == confirmed_tx);
    outgoing(8, kBroadcast); queue(8);
    backend.message_deadlines[8] = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    check_message_timeouts_locked(&backend);
    assert(backend.state.messages[5].delivery == MESH_UNCONFIRMED);
    // A late local implicit ACK can still resolve the app timeout. Relay metadata
    // is optional and its absence must not cause the ACK to be dropped.
    routing(self, self, 8, ack);
    assert(backend.state.messages[5].delivery == MESH_ACKNOWLEDGED);
    // Receiving another node's text with the same id must never change its status.
    append_message(backend.state, peer, 1, "Hello", 5, MESH_RECEIVED, 10, self, 0);
    routing(self, self, 10, missing_key);
    assert(backend.state.messages[6].delivery == MESH_RECEIVED);
    outgoing(9); routing(peer, self, 9, {0x18, 0x23});
    assert(backend.state.messages[7].routing_error == 35 && backend.state.messages[7].delivery == MESH_FAILED);
    outgoing(11, kBroadcast); queue(11);
    routing(peer, self, 11, ack); // Keep accepting a remote broadcast receipt too.
    assert(backend.state.messages[8].delivery == MESH_ACKNOWLEDGED);
}

static void check_node_info_ping() {
    assert(node_info_ping() == (std::vector<uint8_t>{0x3a, 0x02, 0x08, 0x01}));
    mesh_backend backend;
    backend.state.active = backend.state.config_ready = true;
    backend.socket = socket_t(42); // No IO in this queue-only check.
    assert(mesh_backend_announce(&backend));
    assert(backend.commands.size() == 1 && backend.commands.front().announce_nodes);
    assert(!mesh_backend_announce(&backend)); // Coalesce clicks before worker handles refresh.
    backend.commands.clear();
    backend.node_announce_after = std::chrono::steady_clock::now() + std::chrono::seconds(60); // Worker sent the ping.
    assert(mesh_backend_announce(&backend));
    assert(!backend.commands.front().announce_nodes); // Still read DB; don't flood the radio.
    backend.commands.clear();
    backend.node_announce_after = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    assert(mesh_backend_announce(&backend) && backend.commands.front().announce_nodes);
}

static void check_apply_readback_details() {
    mesh_backend backend;
    mesh_config_defaults(&backend.config);
    backend.apply_before = backend.config;
    backend.apply_before.region = 0;
    backend.apply_before.tx_enabled = false;
    backend.apply_before.power = 17;
    backend.apply_target = backend.apply_before;
    backend.apply_target.region = 5; // First region selection: JP.
    backend.config = backend.apply_target;
    backend.config.tx_enabled = true;
    backend.config.power = 13; // RadioInterface normalizes power; AdminModule enables initial TX.
    backend.apply_pending = true;
    finish_apply_readback_locked(&backend);
    assert(!backend.apply_pending && !backend.state.error && backend.state.config_status == MESH_CONFIG_ADJUSTED);
    assert(strstr(backend.state.config_detail, "TX power 17 -> 13 dBm"));
    assert(strstr(backend.state.config_detail, "Transmit off -> on"));
    notice(&backend, "Unrelated chat status");
    assert(strstr(backend.state.config_detail, "Transmit off -> on")); // Save result survives later activity.
    backend.apply_target.power = 0;
    finish_apply_readback_locked(&backend);
    assert(backend.state.config_status == MESH_CONFIG_ADJUSTED && strstr(backend.state.config_detail, "Auto -> 13"));
    backend.config.region = 4;
    finish_apply_readback_locked(&backend);
    assert(backend.state.config_status == MESH_CONFIG_MISMATCH && backend.state.error);
    assert(strstr(backend.state.config_detail, "Region 5 -> 4"));
    backend.config.region = 5;
    strcpy(backend.config.short_name, "FAIL");
    finish_apply_readback_locked(&backend);
    assert(backend.state.config_status == MESH_CONFIG_MISMATCH && strstr(backend.state.config_detail, "Short name differs"));
    strcpy(backend.config.short_name, backend.apply_target.short_name);
    backend.apply_before.region = 5; // Explicit TX off on an already-configured device must remain a mismatch.
    finish_apply_readback_locked(&backend);
    assert(backend.state.config_status == MESH_CONFIG_MISMATCH);
    backend.apply_target = backend.config;
    finish_apply_readback_locked(&backend);
    assert(backend.state.config_status == MESH_CONFIG_VERIFIED && !backend.state.error);
    strcpy(backend.apply_target.key, "private-channel-key");
    finish_apply_readback_locked(&backend);
    assert(backend.state.config_status == MESH_CONFIG_MISMATCH && strstr(backend.state.config_detail, "Channel key differs"));
    assert(!strstr(backend.state.config_detail, "private-channel-key"));
}

static void check_identity_defaults() {
    mesh_backend backend;
    mesh_config_defaults(&backend.config);
    begin_config_sync_locked(&backend);
    Writer user;
    user.bytes(2, {'M','e','s','h','t','a','s','t','i','c',' ','3','b','6','e'});
    user.bytes(3, {'3','b','6','e'});
    user.bytes(4, {0xf0,0x40,0xaf,0x90,0x3b,0x6e});
    user.bytes(8, std::vector<uint8_t>(32, 0x42));
    Writer node; node.varint(1, 0x2d1888e7); node.bytes(2, user.data);
    parse_node(node.data.data(), node.data.size(), &backend);
    assert(!backend.state.identity_default); // Await the actual MyInfo id.
    Writer my; my.varint(1, 0x2d1888e7); Writer envelope; envelope.bytes(3, my.data);
    parse_from_radio(envelope.data.data(), envelope.data.size(), &backend);
    assert(backend.state.identity_default);
    assert(!strcmp(backend.config.name, "Meshtastic 3b6e") && !strcmp(backend.config.short_name, "3b6e"));
    assert(backend.owner_proto == user.data && backend.commands.empty()); // No automatic owner write.

    mesh_config_t config = backend.config;
    strcpy(config.name, "Camp base");
    assert(!default_owner_identity(user.data, config, backend.state.self));
    config = backend.config; strcpy(config.short_name, "BASE");
    assert(!default_owner_identity(user.data, config, backend.state.self));
    config = backend.config; strcpy(config.name, "Meshtastic abcd"); strcpy(config.short_name, "abcd");
    assert(!default_owner_identity(user.data, config, backend.state.self)); // Don't guess from any hex-looking name.
    config = backend.config;
    Writer licensed = user; licensed.varint(6, 1);
    assert(!default_owner_identity(licensed.data, config, backend.state.self));
    assert(!default_owner_identity(user.data, config, 0));
    assert(!default_owner_identity(user.data, config, kBroadcast));
    strcpy(config.name, "Meshtastic 88e7"); strcpy(config.short_name, "88e7");
    assert(default_owner_identity({}, config, backend.state.self));
    config.name[0] = config.short_name[0] = 0;
    assert(default_owner_identity({}, config, backend.state.self));
    mesh_config_defaults(&config);
    assert(default_owner_identity({}, config, backend.state.self));

    // Apply serializes the chosen names while retaining MAC and security fields.
    strcpy(config.name, "Meshtastic 88e7"); strcpy(config.short_name, "88e7");
    auto admin = admin_set_owner(&backend, config);
    Reader reader{admin.data(), admin.size()}; uint32_t field; uint8_t wire;
    const uint8_t * bytes; size_t size;
    assert(reader.field(field, wire) && field == 32 && wire == 2 && reader.bytes(bytes, size));
    Reader owner{bytes, size}; bool key_seen = false, mac_seen = false;
    while(owner.pos < owner.size) {
        assert(owner.field(field, wire));
        if(field == 4 || field == 8) {
            assert(wire == 2 && owner.bytes(bytes, size));
            if(field == 4) { assert(size == 6 && bytes[4] == 0x3b && bytes[5] == 0x6e); mac_seen = true; }
            else { assert(size == 32 && bytes[0] == 0x42 && bytes[31] == 0x42); key_seen = true; }
        } else assert(owner.skip(wire));
    }
    assert(key_seen && mac_seen);
}

static void check_live_node_updates() {
    mesh_backend backend;
    mesh_config_defaults(&backend.config);
    backend.state.self = 0x2d1888e7;
    backend.state.active = backend.state.config_ready = true;
    backend.state.config_revision = 8;
    backend.state.channels[3].enabled = true;
    auto advertisement = [&](uint32_t from, uint32_t to, const std::vector<uint8_t> & user) {
        Writer d; d.varint(1, 4); d.bytes(2, user);
        Writer p; p.fixed32(1, from); p.fixed32(2, to); p.bytes(4, d.data);
        parse_packet(p.data.data(), p.data.size(), &backend);
    };
    Writer user; user.bytes(2, { 'N','e','w',' ','n','a','m','e' }); user.bytes(3, { 'N','E','W' });
    advertisement(0xb715d37d, kBroadcast, user.data);
    assert(backend.nodes_refresh_pending && backend.state.node_count == 0);
    const auto scheduled = backend.nodes_refresh_after;
    advertisement(0xb715d37d, kBroadcast, user.data);
    assert(backend.nodes_refresh_after == scheduled); // Burst does not postpone reads.
    begin_nodes_sync_locked(&backend);
    assert(!backend.nodes_refresh_pending && backend.nodes_sync_requested && !backend.sync_requested);
    assert(backend.state.config_ready && backend.state.channels[3].enabled);
    assert(backend.state.config_revision == 8);
    // Names come from the daemon's accepted record, not the over-air claim.
    Writer stored_user; stored_user.bytes(2, { 'T','r','u','s','t','e','d' }); stored_user.bytes(3, { 'D','B' });
    Writer node; node.varint(1, 0xb715d37d); node.bytes(2, stored_user.data);
    Writer envelope; envelope.bytes(4, node.data);
    parse_from_radio(envelope.data.data(), envelope.data.size(), &backend);
    assert(backend.state.node_count == 1 && !strcmp(backend.state.nodes[0].short_name, "DB"));
    assert(!strcmp(backend.state.nodes[0].name, "Trusted"));
    Writer wrong_complete; wrong_complete.varint(7, 123);
    parse_from_radio(wrong_complete.data.data(), wrong_complete.data.size(), &backend);
    assert(backend.nodes_sync_requested);
    Writer complete; complete.varint(7, kOnlyNodesNonce);
    parse_from_radio(complete.data.data(), complete.data.size(), &backend);
    assert(!backend.nodes_sync_requested && backend.state.config_ready && backend.state.config_revision == 8);
    advertisement(0xb715d37d, kBroadcast, stored_user.data);
    advertisement(backend.state.self, kBroadcast, user.data);
    advertisement(0xb715d37d, 0x123, user.data);
    advertisement(0xb715d37d, kBroadcast, {0x1a, 2, 'x'}); // Truncated User.
    assert(!backend.nodes_refresh_pending);
    advertisement(0xb715d37d, backend.state.self, user.data);
    assert(backend.nodes_refresh_pending && backend.nodes_refresh_after >= backend.nodes_read_after);
    // Rename replaces the record with the same id; it cannot add a second contact.
    node.data.clear(); node.varint(1, 0xb715d37d); node.bytes(2, user.data);
    parse_node(node.data.data(), node.data.size(), &backend);
    assert(backend.state.node_count == 1 && !strcmp(backend.state.nodes[0].short_name, "NEW"));

    backend.config_nonce = 69419;
    assert(begin_config_sync_locked(&backend) == 69422); // No accidental partial config handshake.
}

static void check_malformed_queue_status() {
    mesh_backend backend;
    backend.state.self = 123;
    assert(append_message(backend.state, 123, 1, "Test", 4, MESH_QUEUED, 9, 456, 0));
    for(const std::vector<uint8_t> & q : {std::vector<uint8_t>{0x20, 9, 0x08, 0x80},
                                      std::vector<uint8_t>{0x20, 9, 0x0a, 0}}) {
        Writer envelope; envelope.bytes(11, q);
        parse_from_radio(envelope.data.data(), envelope.data.size(), &backend);
        assert(backend.state.messages[0].delivery == MESH_QUEUED && backend.state.tx == 0);
    }
    Writer q; q.varint(4, 9); q.varint(1, uint64_t(int64_t(-1)));
    Writer envelope; envelope.bytes(11, q.data);
    parse_from_radio(envelope.data.data(), envelope.data.size(), &backend);
    assert(backend.state.messages[0].delivery == MESH_FAILED && strstr(backend.state.message, "(-1)"));
}

static void check_automatic_keys() {
    mesh_backend b;
    mesh_config_defaults(&b.config);
    b.state.self = 0x12345678; b.state.active = b.state.config_ready = true;
    b.state.channels[3].enabled = true; b.primary_channel = 3;
    const uint32_t peer = 0x87654321;
    known_key(b, peer, false);
    mesh_backend_prepare_peer(&b, peer);
    assert(b.key_exchanges.size() == 1 && b.key_exchanges[0].status == MESH_KEY_CHECKING);
    auto deadline = b.key_exchanges[0].deadline;
    mesh_backend_prepare_peer(&b, peer); // Repeated opens do not keep extending the wait.
    assert(b.key_exchanges[0].deadline == deadline);
    assert(mesh_backend_send_to(&b, "Wait for key", peer));
    assert(b.state.messages[0].delivery == MESH_WAITING_KEY && b.commands.empty());
    assert(b.key_waiting_texts.size() == 1 && b.message_deadlines.empty());
    assert(mesh_backend_send(&b, "Group remains available"));
    assert(b.commands.size() == 1 && b.commands[0].destination == kBroadcast);
    mesh_backend_prepare_peer(&b, 0); // Leaving the conversation retains explicitly queued text.
    assert(b.key_exchanges.size() == 1);
    finish_key_read_locked(&b); update_peer_keys_locked(&b);
    assert(b.key_exchanges[0].status == MESH_KEY_WAITING && b.key_waiting_texts.size() == 1);

    // Receiving an airborne identity with unchanged names but a new key must trigger
    // an authoritative read. It cannot make a possibly rejected key ready by itself.
    Writer user; user.bytes(2, {'K','e','y',' ','p','e','e','r'}); user.bytes(3, {'K','E','Y'});
    user.bytes(8, std::vector<uint8_t>(32, 0x42));
    Writer data; data.varint(1, 4); data.bytes(2, user.data);
    Writer packet; packet.fixed32(1, peer); packet.fixed32(2, kBroadcast); packet.bytes(4, data.data);
    parse_packet(packet.data.data(), packet.data.size(), &b);
    assert(b.nodes_refresh_pending && !peer_key_ready_locked(&b, peer));
    update_peer_keys_locked(&b); assert(b.key_waiting_texts.size() == 1);
    // Malformed/all-zero public keys are not usable keys.
    for(size_t length : {size_t(31), size_t(32), size_t(33)}) {
        Writer malformed; malformed.bytes(8, std::vector<uint8_t>(length, 0));
        Writer node; node.varint(1, peer); node.bytes(2, malformed.data);
        parse_node(node.data.data(), node.data.size(), &b);
        assert(!peer_key_ready_locked(&b, peer));
    }
    known_key(b, peer); update_peer_keys_locked(&b);
    assert(b.key_waiting_texts.empty() && b.commands.size() == 2);
    assert(b.commands[1].destination == peer && b.state.messages[0].delivery == MESH_QUEUED);
    assert(b.message_deadlines.empty()); // The response clock starts at dispatch, not during key exchange.
    update_peer_keys_locked(&b); assert(b.commands.size() == 2); // Release once only.

    const uint32_t silent = 0x99999999;
    assert(mesh_backend_send_to(&b, "Do not send on timeout", silent));
    auto & waiting = b.key_exchanges.back(); waiting.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    update_peer_keys_locked(&b);
    assert(b.state.messages[2].delivery == MESH_NOT_SENT && b.key_waiting_texts.empty());
    assert(b.key_exchanges.back().status == MESH_KEY_TIMEOUT);
    known_key(b, silent); update_peer_keys_locked(&b);
    assert(b.commands.size() == 2 && b.state.messages[2].delivery == MESH_NOT_SENT); // A late key never sends timed-out text.
    assert(mesh_backend_send_to(&b, "Key arrives after deadline", 0x33333333));
    b.key_exchanges.back().deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    known_key(b, 0x33333333); update_peer_keys_locked(&b);
    assert(b.state.messages[3].delivery == MESH_NOT_SENT && b.commands.size() == 2);

    mesh_backend_prepare_peer(&b, 0x44444444);
    assert(b.key_exchanges.back().status == MESH_KEY_CHECKING);
    mesh_backend_prepare_peer(&b, 0);
    assert(std::none_of(b.key_exchanges.begin(), b.key_exchanges.end(), [](const auto & e) { return e.peer == 0x44444444; }));
    // Preserve the daemon's licensed (non-PKI) behavior, never invent a new encryption policy.
    known_key(b, b.state.self, false, true);
    assert(mesh_backend_send_to(&b, "Licensed direct", 0x55555555));
    assert(b.key_waiting_texts.empty() && b.commands.back().destination == 0x55555555);
}

static mesh_snapshot_t await_ready(mesh_backend_t * backend) {
    mesh_snapshot_t state{};
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    do {
        mesh_backend_snapshot(backend, &state);
        if(state.active && state.config_ready) return state;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    } while(std::chrono::steady_clock::now() < deadline);
    fprintf(stderr, "Sync failed: %s\n", state.message);
    std::abort();
}

int main(int argc, char ** argv) {
    assert(getenv("MESHTASTIC_APP_CONFIG")); // Tests always use an isolated cache.
    if(argc == 1) {
        check_cache(); check_protocol(); check_node_metadata(); check_conversations();
        check_routing_receipts(); check_node_info_ping();
        check_live_node_updates(); check_malformed_queue_status();
        check_identity_defaults();
        check_apply_readback_details();
        check_automatic_keys();
        puts("Backend regression tests passed");
        return 0;
    }
    assert(argc == 3);
    const std::string scenario = argv[2];
    mesh_backend_t * backend = mesh_backend_create();
    mesh_config_t config;
    mesh_backend_config(backend, &config);
    snprintf(config.host, sizeof(config.host), "127.0.0.1");
    config.port = unsigned(strtoul(argv[1], nullptr, 10));
    assert(mesh_backend_start(backend, &config));
    if(scenario == "closed" || scenario == "incomplete") {
        mesh_snapshot_t state{};
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        do {
            mesh_backend_snapshot(backend, &state);
            if(!state.active && !state.busy) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(!state.active && !state.busy && !state.config_ready);
        const char * expected = scenario == "closed" ? "meshtasticd closed" : "missing: device";
        assert(strstr(state.connection_detail, expected));
        assert(!strcmp(state.connection_detail, state.last_connection_error));
        assert(!strcmp(state.message, state.last_connection_error));
        mesh_backend_destroy(backend);
        puts("Connection diagnostic scenario passed");
        return 0;
    }
    mesh_snapshot_t ready = await_ready(backend);
    assert(!ready.last_connection_error[0]);
    assert(strstr(ready.connection_detail, "Ready:"));
    mesh_backend_config(backend, &config);
    assert(config.region == (scenario == "first_setup" ? 0u : 4u) && !config.channel[0] && config.role == 0);
    if(scenario == "node_ping" || scenario == "node_updates") {
        assert(mesh_backend_announce(backend));
        const uint32_t revision = ready.config_revision;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            mesh_backend_snapshot(backend, &ready);
            if(ready.node_count == 2 && !strcmp(ready.nodes[1].short_name, "NEW")) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(ready.config_ready && ready.config_revision == revision);
        assert(ready.node_count == 2 && !strcmp(ready.nodes[1].short_name, "NEW"));
        assert(ready.channels[3].enabled && ready.primary_channel == 3);
        assert(mesh_backend_send_to(backend, "After refresh", 0x87654321));
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            mesh_backend_snapshot(backend, &ready);
            if(ready.tx == 1) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(ready.tx == 1); // No nested handshake traps queued text.
    } else if(scenario.rfind("keys_", 0) == 0) {
        mesh_backend_prepare_peer(backend, 0x87654321);
        assert(mesh_backend_send(backend, "Group is independent"));
        assert(mesh_backend_send_to(backend, "Send after key", 0x87654321));
        if(scenario == "keys_multi") assert(mesh_backend_send_to(backend, "Second peer", 0x87654322));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(18);
        bool expired = false;
        do {
            mesh_backend_snapshot(backend, &ready);
            if(scenario == "keys_timeout" && !expired && strstr(ready.message, "Key request observed")) {
                std::lock_guard<std::mutex> lock(backend->mutex);
                for(auto & exchange : backend->key_exchanges)
                    exchange.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
                expired = true;
            }
            if(scenario == "keys_timeout" || scenario == "keys_disconnect") {
                if(ready.message_count == 2 && ready.messages[1].delivery == MESH_NOT_SENT) break;
            } else if(ready.tx == (scenario == "keys_multi" ? 3u : 2u)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(ready.message_count == (scenario == "keys_multi" ? 3u : 2u));
        assert(ready.messages[0].to == kBroadcast && ready.messages[0].delivery == MESH_SENT);
        if(scenario == "keys_timeout" || scenario == "keys_disconnect") {
            assert(ready.messages[1].delivery == MESH_NOT_SENT && ready.tx == 1);
            assert(backend->key_waiting_texts.empty());
        } else {
            assert(ready.tx == (scenario == "keys_multi" ? 3u : 2u));
            assert(ready.messages[1].delivery == MESH_SENT && backend->key_waiting_texts.empty());
        }
    } else if(scenario == "routing") {
        assert(mesh_backend_send_to(backend, "Missing key", 0x87654321));
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            mesh_backend_snapshot(backend, &ready);
            if(ready.messages[0].delivery == MESH_FAILED) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(ready.messages[0].delivery == MESH_FAILED && ready.messages[0].routing_error == 39);
    } else if(scenario == "chat") {
        assert(mesh_backend_send(backend, "Group message"));
        assert(mesh_backend_send_to(backend, "Direct message", 0x87654321));
        mesh_snapshot_t state{};
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            mesh_backend_snapshot(backend, &state);
            if(state.tx == 2 && state.rx == 2) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(state.tx == 2 && state.rx == 2 && state.message_count == 4);
        assert(state.messages[0].to == kBroadcast && state.messages[0].channel == 3);
        assert(state.messages[0].delivery == MESH_ACKNOWLEDGED);
        assert(state.messages[1].to == 0x87654321 && state.messages[1].channel == 3);
        assert(state.messages[1].delivery == MESH_SENT); // Queue acceptance is not a peer ACK.
        assert(state.messages[2].to == kBroadcast && state.messages[2].channel == 3);
        assert(state.messages[3].from == 0x87654321 && state.messages[3].to == state.self);
    } else if(scenario == "noop") {
        assert(mesh_backend_apply_config(backend, &config));
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
    } else {
        if(scenario == "first_setup") config.region = 5;
        if(scenario == "lora_no_reboot") config.region = 3;
        if(scenario == "reboot") {
            config.region = 3;
            config.role = 2;
            snprintf(config.name, sizeof(config.name), "Test owner");
        }
        if(scenario != "first_setup") snprintf(config.channel, sizeof(config.channel), "Test");
        assert(mesh_backend_apply_config(backend, &config));
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        mesh_snapshot_t state{};
        do {
            mesh_backend_snapshot(backend, &state);
            if(state.config_status == MESH_CONFIG_VERIFIED || state.config_status == MESH_CONFIG_MISMATCH ||
               state.config_status == MESH_CONFIG_ADJUSTED) break;
            if(!state.active && !state.busy) {
                mesh_config_t connection;
                mesh_backend_config(backend, &connection);
                assert(mesh_backend_start(backend, &connection));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } while(std::chrono::steady_clock::now() < deadline);
        assert(state.config_status == (scenario == "reject" ? MESH_CONFIG_MISMATCH :
                                       scenario == "first_setup" ? MESH_CONFIG_ADJUSTED : MESH_CONFIG_VERIFIED));
        mesh_backend_config(backend, &config);
        assert(strcmp(config.channel, scenario == "reject" || scenario == "first_setup" ? "" : "Test") == 0);
        if(scenario == "first_setup") {
            assert(config.region == 5 && config.power == 13 && config.tx_enabled && !state.error);
            assert(strstr(state.config_detail, "TX power 17 -> 13 dBm") && strstr(state.config_detail, "Transmit off -> on"));
        }
    }
    mesh_backend_destroy(backend);
    puts("TCP scenario passed");
}
