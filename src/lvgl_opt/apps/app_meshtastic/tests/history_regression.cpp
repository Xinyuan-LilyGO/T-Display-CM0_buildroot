// Build like backend_regression.cpp. The runner below supplies an isolated config path.
#include "../src/mesh_backend.cpp"
#include "../src/chat_state.h"
#include <cassert>

constexpr uint32_t self_node = 0x12345678, peer_node = 0x87654321;
static void local_device(mesh_backend * b) {
    std::lock_guard<std::mutex> lock(b->mutex);
    b->state.self = self_node;
    b->state.active = b->state.config_ready = true;
    b->state.channels[3].enabled = true;
    b->primary_channel = 3;
    b->state.node_count = 1;
    b->state.nodes[0].id = peer_node;
    b->state.nodes[0].has_public_key = true;
    memset(b->state.nodes[0].public_key, 0x42, 32);
}
static void incoming(mesh_backend * b, uint32_t id, uint32_t to, unsigned channel, const char * text, uint32_t from = peer_node) {
    Writer packet;
    packet.fixed32(1, from); packet.fixed32(2, to); packet.varint(3, channel);
    packet.fixed32(6, id); packet.fixed32(7, 1795503600);
    packet.bytes(4, data_message(text));
    Writer envelope; envelope.bytes(2, packet.data);
    parse_from_radio(envelope.data.data(), envelope.data.size(), b);
}
static mesh_snapshot_t snapshot(mesh_backend * b) {
    mesh_snapshot_t s{}; mesh_backend_snapshot(b, &s); return s;
}
static void wait_saved(mesh_backend * b) {
    for(unsigned i=0; i<500; ++i) {
        {
            std::lock_guard<std::mutex> lock(b->mutex);
            if(b->history_saved_revision == b->history_revision) {
                assert(!b->state.history_error);
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(false && "History did not save in time");
}
static void seed(mesh_backend * b) {
    local_device(b);
    incoming(b, 100, kBroadcast, 3, "Group: hello\nUTF-8 \xe4\xbd\xa0\xe5\xa5\xbd");
    incoming(b, 101, self_node, 0, "Private unread");
    incoming(b, 100, kBroadcast, 3, "Group: hello\nUTF-8 \xe4\xbd\xa0\xe5\xa5\xbd"); // Duplicate replay.
    assert(snapshot(b).message_count == 2);
    mesh_backend_mark_read(b, kBroadcast, 3, snapshot(b).message_sequence);
    assert(mesh_backend_send_to(b, "Acknowledged direct", peer_node));
    auto id = snapshot(b).messages[2].id;
    Writer ack; ack.varint(3, 0);
    {
        std::lock_guard<std::mutex> lock(b->mutex);
        parse_routing_locked(ack.data.data(), ack.data.size(), b, peer_node, self_node, id, 0);
    }
    assert(mesh_backend_send_to(b, "Rejected direct", peer_node));
    id = snapshot(b).messages[3].id;
    Writer nack; nack.varint(3, 39);
    {
        std::lock_guard<std::mutex> lock(b->mutex);
        parse_routing_locked(nack.data.data(), nack.data.size(), b, self_node, self_node, id, 0);
    }
    assert(mesh_backend_send(b, "Pending at process exit"));
    assert(mesh_backend_send_to(b, "Key wait at process exit", 0x77777777));
    assert(snapshot(b).messages[5].delivery == MESH_WAITING_KEY);
}
static void verify_reopen(mesh_backend * b) {
    auto s = snapshot(b);
    assert(s.message_count == 6 && s.message_sequence == 6);
    assert(!s.active && !s.config_ready && s.rx == 0 && s.tx == 0);
    assert(s.messages[0].read && !s.messages[1].read);
    assert(s.messages[0].timestamp == 1795503600 && strstr(s.messages[0].text, "\xe4\xbd\xa0\xe5\xa5\xbd"));
    assert(s.messages[2].delivery == MESH_ACKNOWLEDGED);
    assert(s.messages[3].delivery == MESH_FAILED && s.messages[3].routing_error == 39);
    assert(s.messages[4].delivery == MESH_UNCONFIRMED);
    assert(s.messages[5].delivery == MESH_NOT_SENT);
    assert(b->commands.empty() && b->message_deadlines.empty()); // Never resend restored text.
    mesh_chat_t group{kBroadcast, 0, 3, {}}, dm{peer_node, 0, 0, {}};
    assert(mesh_chat_unread(&group, &s) == 0 && mesh_chat_unread(&dm, &s) == 1);
    local_device(b);
    incoming(b, 100, kBroadcast, 3, "Group: hello\nUTF-8 \xe4\xbd\xa0\xe5\xa5\xbd");
    incoming(b, 101, self_node, 0, "Private unread");
    assert(snapshot(b).message_count == 6 && snapshot(b).rx == 0);
    // Same id on another channel is a distinct conversation; new cached data still arrives.
    incoming(b, 100, kBroadcast, 2, "Different channel");
    incoming(b, 102, self_node, 0, "Arrived while app was closed");
    assert(snapshot(b).message_count == 8 && snapshot(b).rx == 2);
}
static void bounds_and_failures(mesh_backend * b) {
    // Keep records isolated by TCP endpoint, including pending updates at the switch.
    auto original = b->config, other = original;
    other.port = original.port + 1;
    select_history(b, other);
    assert(snapshot(b).message_count == 0);
    local_device(b);
    incoming(b, 123, self_node, 0, "Other daemon");
    select_history(b, original);
    assert(snapshot(b).message_count == 8);
    select_history(b, other);
    assert(snapshot(b).message_count == 1 && !strcmp(snapshot(b).messages[0].text, "Other daemon"));
    // A full daemon replay is larger than the old 48-message app buffer.
    for(uint32_t id = 1000; id < 1600; ++id) incoming(b, id, kBroadcast, 3, "Replay text");
    auto full = snapshot(b);
    assert(full.message_count == MESH_MESSAGES_MAX && full.messages[0].id == 1100);
    select_history(b, original);
    select_history(b, other);
    full = snapshot(b);
    assert(full.message_count == MESH_MESSAGES_MAX && full.messages[499].id == 1599);
    local_device(b);
    incoming(b, 1599, kBroadcast, 3, "Replay text");
    assert(snapshot(b).message_count == MESH_MESSAGES_MAX && snapshot(b).message_sequence == full.message_sequence);

    stop_history_writer(b);
    const auto path = b->history_path;
    // CRC corruption cannot partially restore messages or overwrite the original silently.
    { std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary); assert(file); file.seekp(30); file.put('\xff'); }
    std::vector<mesh_message_t> restored;
    assert(mesh_history::load(path, restored) == mesh_history::Load::invalid && restored.empty());
    select_history(b, original);
    select_history(b, other);
    assert(snapshot(b).history_error && snapshot(b).message_count == 0);
    bool backed_up = false;
    for(const auto & file : std::filesystem::directory_iterator(std::filesystem::path(path).parent_path()))
        if(file.path().string().find(path + ".damaged-") == 0) backed_up = true;
    assert(backed_up);
    local_device(b); incoming(b, 2000, self_node, 0, "After damaged history");
    stop_history_writer(b);
    assert(mesh_history::load(path, restored) == mesh_history::Load::loaded && restored.size() == 1);
    // Truncation and oversized files are rejected before installing any records.
    { std::ofstream file(path, std::ios::binary); file << "MCHAT01\n"; }
    assert(mesh_history::load(path, restored) == mesh_history::Load::invalid);
    { std::ofstream file(path, std::ios::binary); file << std::string(200000, 'x'); }
    assert(mesh_history::load(path, restored) == mesh_history::Load::invalid);
    select_history(b, original);

    // I/O failure preserves memory, reports the failure, and retries after storage is repaired.
    auto blocked = original; blocked.port += 2;
    char config_path[512]; assert(config_file_path(config_path, sizeof(config_path)));
    const auto blocked_path = mesh_history::path_for(config_path, blocked);
    select_history(b, blocked);
    std::filesystem::create_directory(blocked_path); // Block atomic replace at the destination.
    local_device(b); incoming(b, 3000, self_node, 0, "Must survive a storage retry");
    for(unsigned i=0; i<200 && !snapshot(b).history_error; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(snapshot(b).history_error && snapshot(b).message_count == 1);
    // Reconnect must not discard in-memory messages while storage is failing.
    select_history(b, blocked); assert(snapshot(b).message_count == 1);
    std::filesystem::remove(blocked_path);
    stop_history_writer(b); // Flush immediately on exit, without waiting for the retry timer.
    assert(mesh_history::load(blocked_path, restored) == mesh_history::Load::loaded && restored.size() == 1);
    assert(!snapshot(b).history_error);
}
static bool has_text(const mesh_snapshot_t & s, const char * text) {
    for(size_t i = 0; i < s.message_count; ++i) if(!strcmp(s.messages[i].text, text)) return true;
    return false;
}
static void clear_chat_seed(mesh_backend * b) {
    local_device(b);
    incoming(b, 400, kBroadcast, 3, "Delete group");
    incoming(b, 401, kBroadcast, 2, "Keep other channel");
    incoming(b, 402, self_node, 0, "Delete private channel zero");
    incoming(b, 403, self_node, 3, "Delete private channel three");
    incoming(b, 404, self_node, 0, "Keep other contact", 0x77777777);
    assert(mesh_backend_send(b, "Keep queued group"));
    assert(mesh_backend_send(b, "Keep relay wait"));
    const uint32_t relay_id = snapshot(b).messages[6].id;
    Writer q; q.varint(4, relay_id); Writer envelope; envelope.bytes(11, q.data);
    parse_from_radio(envelope.data.data(), envelope.data.size(), b);
    b->state.nodes[0].has_public_key = false;
    assert(mesh_backend_send_to(b, "Keep key wait", peer_node));
    auto before = snapshot(b);
    assert(before.messages[6].delivery == MESH_SENT && before.messages[7].delivery == MESH_WAITING_KEY);
    incoming(b, 405, kBroadcast, 3, "Keep new group");
    incoming(b, 406, self_node, 0, "Keep new private");
    const auto commands = b->commands.size(), key_waits = b->key_waiting_texts.size();
    const auto deadlines = b->message_deadlines;
    const auto current = snapshot(b);
    size_t removed = 99, pending = 99;
    assert(!mesh_backend_clear_chat(b, kBroadcast, 3, before.message_sequence, before.history_generation + 1, &removed, &pending));
    assert(removed == 0 && pending == 0 && snapshot(b).message_count == 10);
    assert(!mesh_backend_clear_chat(b, 0, 0, before.message_sequence, before.history_generation, nullptr, nullptr));
    assert(!mesh_backend_clear_chat(b, kBroadcast, 8, before.message_sequence, before.history_generation, nullptr, nullptr));
    assert(mesh_backend_clear_chat(b, kBroadcast, 3, before.message_sequence, before.history_generation, &removed, &pending));
    assert(removed == 1 && pending == 2);
    assert(mesh_backend_clear_chat(b, peer_node, 3, before.message_sequence, before.history_generation, &removed, &pending));
    assert(removed == 2 && pending == 1); // A DM includes both channels, but not the other peer.
    auto after = snapshot(b);
    assert(after.message_count == 7 && after.message_sequence == current.message_sequence);
    assert(after.tx == current.tx && after.rx == current.rx);
    assert(!has_text(after, "Delete group") && !has_text(after, "Delete private channel zero") && !has_text(after, "Delete private channel three"));
    assert(has_text(after, "Keep new group") && has_text(after, "Keep new private"));
    assert(b->commands.size() == commands && b->key_waiting_texts.size() == key_waits && b->message_deadlines == deadlines);
    mesh_chat_t dm{peer_node, 0, 0, {}}, other{0x77777777, 0, 0, {}};
    assert(mesh_chat_unread(&dm, &after) == 1 && mesh_chat_unread(&other, &after) == 1);
    // Repeating confirmation cannot touch messages newer than its snapshot.
    assert(mesh_backend_clear_chat(b, peer_node, 0, before.message_sequence, before.history_generation, &removed, &pending));
    assert(removed == 0 && pending == 1);
    // A receipt can still finish the retained send after clearing.
    Writer ack; ack.varint(3, 0);
    { std::lock_guard<std::mutex> lock(b->mutex);
      parse_routing_locked(ack.data.data(), ack.data.size(), b, self_node, self_node, relay_id, 0); }
    assert(b->message_deadlines.count(relay_id) == 0);
    // Queue the removal while a normal history write may still be active.
    wait_saved(b);
    std::vector<mesh_message_t> disk;
    assert(mesh_history::load(b->history_path, disk) == mesh_history::Load::loaded && disk.size() == 7);
    auto saved = snapshot(b);
    assert(saved.history_revision == saved.history_saved_revision && saved.history_revision > 0);
}
static void clear_chat_verify(mesh_backend * b) {
    auto s = snapshot(b);
    assert(s.message_count == 7 && !s.history_error);
    assert(!has_text(s, "Delete group") && !has_text(s, "Delete private channel zero") && !has_text(s, "Delete private channel three"));
    assert(has_text(s, "Keep other channel") && has_text(s, "Keep other contact") && has_text(s, "Keep new private"));
    size_t removed = 0, pending = 0;
    // Offline clearing also works, including sends restored from a prior process.
    assert(mesh_backend_clear_chat(b, peer_node, 0, s.message_sequence, s.history_generation, &removed, &pending));
    assert(removed == 2 && pending == 0);
    wait_saved(b);
    // A failed disk replace must be reported; the retry must not resurrect deletions.
    const auto path = b->history_path;
    std::filesystem::rename(path, path + ".before-clear");
    std::filesystem::create_directory(path);
    assert(mesh_backend_clear_chat(b, kBroadcast, 3, s.message_sequence, s.history_generation, &removed, &pending));
    assert(removed == 3 && pending == 0);
    for(unsigned i = 0; i < 200 && !snapshot(b).history_error; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(snapshot(b).history_error && snapshot(b).message_count == 2);
    const auto failed = snapshot(b);
    assert(failed.history_saved_revision < failed.history_revision);
    std::filesystem::remove(path);
    stop_history_writer(b);
    std::vector<mesh_message_t> disk;
    assert(mesh_history::load(path, disk) == mesh_history::Load::loaded && disk.size() == 2);
    assert(!snapshot(b).history_error);
    assert(snapshot(b).history_saved_revision == failed.history_revision);
    assert(!mesh_backend_clear_chat(b, kBroadcast, 2, s.message_sequence, s.history_generation, &removed, &pending));
    assert(snapshot(b).message_count == 2); // Paused storage cannot silently accept a deletion.
}
int main(int argc, char ** argv) {
    assert(argc == 3);
#ifdef _WIN32
    _putenv_s("MESHTASTIC_APP_CONFIG", argv[1]);
#else
    setenv("MESHTASTIC_APP_CONFIG", argv[1], 1);
#endif
    auto * b = mesh_backend_create();
    std::string mode = argv[2];
    if(mode == "seed" || mode == "crash") {
        seed(b);
        if(mode == "crash") { wait_saved(b); std::_Exit(0); }
    } else if(mode == "clear_seed") {
        clear_chat_seed(b);
    } else if(mode == "clear_verify") {
        clear_chat_verify(b);
    } else if(mode == "clear_empty") {
        local_device(b); incoming(b, 500, kBroadcast, 3, "Last message");
        auto s = snapshot(b); size_t removed = 0;
        assert(mesh_backend_clear_chat(b, kBroadcast, 3, s.message_sequence, s.history_generation, &removed, nullptr));
        assert(removed == 1 && snapshot(b).message_count == 0);
    } else if(mode == "verify_empty") {
        assert(snapshot(b).message_count == 0 && !snapshot(b).history_error);
    } else if(mode == "verify") {
        verify_reopen(b);
        bounds_and_failures(b);
    } else assert(false);
    mesh_backend_destroy(b);
    puts("History regression passed");
}
