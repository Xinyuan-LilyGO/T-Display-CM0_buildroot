#include "mesh_backend.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <cerrno>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <direct.h>
#include <io.h>
#include <process.h>
#ifdef _MSC_VER
#pragma comment(lib, "Ws2_32.lib")
#endif
using socket_t = SOCKET;
static constexpr socket_t kInvalidSocket = INVALID_SOCKET;
static void close_socket(socket_t s) { closesocket(s); }
static int socket_error() { return WSAGetLastError(); }
static bool would_block(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
static constexpr socket_t kInvalidSocket = -1;
static void close_socket(socket_t s) { close(s); }
static int socket_error() { return errno; }
static bool would_block(int e) { return e == EWOULDBLOCK || e == EAGAIN || e == EINPROGRESS; }
#endif

#include "chat_history.h"

struct mesh_backend {
    struct Command {
        enum Kind { TEXT, REFRESH, APPLY } kind = TEXT;
        std::string text;
        std::vector<std::vector<uint8_t>> admin_requests;
        bool may_reboot = false;
        bool announce_nodes = false;
        uint32_t ticket = 0;
        uint32_t destination = MESH_BROADCAST_NODE;
        unsigned channel = 0, hop_limit = 3;
    };
    std::mutex mutex;
    std::thread worker;
    std::thread history_worker;
    std::condition_variable history_changed;
    std::string history_path;
    uint64_t history_revision = 0, history_saved_revision = 0;
    bool history_stop = false, history_load_warning = false;
    std::atomic<bool> stop{false};
    socket_t socket = kInvalidSocket;
    mesh_config_t config{};
    mesh_snapshot_t state{};
    std::deque<Command> commands;
    std::deque<Command> key_waiting_texts;
    struct KeyExchange {
        uint32_t peer = 0;
        mesh_key_status_t status = MESH_KEY_CHECKING;
        bool key_seen = false;
        std::chrono::steady_clock::time_point deadline{};
    };
    std::vector<KeyExchange> key_exchanges;
    uint32_t focused_peer = 0;
    bool publish_key_pending = false;
    bool private_announce_started = false;
    unsigned private_announces_remaining = 0;
    std::chrono::steady_clock::time_point private_announce_after{};
    std::chrono::steady_clock::time_point key_poll_after{};
    uint32_t config_nonce = 0;
    bool lora_seen = false;
    bool device_seen = false;
    bool owner_seen = false;
    bool channel_seen = false;
    bool sync_requested = false;
    bool nodes_sync_requested = false, nodes_refresh_pending = false;
    bool config_complete_seen = false;
    bool apply_pending = false;
    mesh_config_t apply_target{};
    mesh_config_t apply_before{};
    std::vector<uint8_t> lora_proto, device_proto, owner_proto, channel_proto;
    unsigned primary_channel = 0;
    std::map<uint32_t, std::vector<uint8_t>> node_users;
    std::map<uint32_t, std::chrono::steady_clock::time_point> message_deadlines;
    std::chrono::steady_clock::time_point verify_after{}, apply_deadline{}, sync_deadline{};
    std::chrono::steady_clock::time_point connect_started{}, sync_started{};
    std::chrono::steady_clock::time_point node_announce_after{};
    std::chrono::steady_clock::time_point nodes_read_after{}, nodes_sync_deadline{}, nodes_refresh_after{};
};

namespace {

constexpr uint32_t kBroadcast = MESH_BROADCAST_NODE;
constexpr uint8_t kFrameMagic0 = 0x94;
constexpr uint8_t kFrameMagic1 = 0xc3;
/* Meshtastic v2.8.2 StreamAPI.h: MAX_TO_FROM_RADIO_SIZE.  The two-byte
 * length field is not an invitation to accept arbitrary uint16 payloads;
 * the daemon's protobuf envelope is capped at 512 bytes. */
constexpr size_t kMaxFramePayload = 512;
// PhoneAPI.h in the pinned firmware: return NodeInfo records and completion,
// without replaying configuration, channels or the filesystem manifest.
constexpr uint32_t kOnlyNodesNonce = 69421;

static void notice(mesh_backend * backend, const char * format, ...);
static bool peer_key_ready_locked(const mesh_backend * backend, uint32_t peer);
static bool request_peer_key_locked(mesh_backend * backend, uint32_t peer, bool retry);
static void update_peer_keys_locked(mesh_backend * backend);
static void finish_key_read_locked(mesh_backend * backend);

static void connection_detail_locked(mesh_backend * backend, const char * text, bool failed = false) {
    snprintf(backend->state.connection_detail, sizeof(backend->state.connection_detail), "%s", text);
    if(failed) snprintf(backend->state.last_connection_error, sizeof(backend->state.last_connection_error), "%s", text);
    fprintf(stderr, "[meshtastic connection] %s\n", text);
    ++backend->state.revision;
}

static bool config_file_path(char * path, size_t capacity) {
    const char * configured = getenv("MESHTASTIC_APP_CONFIG");
    const char * user_home = getenv("HOME");
#ifdef _WIN32
    if(!user_home || !*user_home) user_home = getenv("USERPROFILE");
#endif
    int length;
    if(configured && *configured) length = snprintf(path, capacity, "%s", configured);
    else if(user_home && *user_home) length = snprintf(path, capacity, "%s/.config/meshtastic/app.conf", user_home);
    else length = snprintf(path, capacity, "/var/lib/meshtastic/app.conf");
    return length > 0 && size_t(length) < capacity;
}

static void history_dirty_locked(mesh_backend * backend) {
    ++backend->history_revision;
    backend->history_changed.notify_one();
}

static void history_status_locked(mesh_backend * backend, bool failed, const char * detail) {
    if(backend->state.history_error == failed && !strcmp(backend->state.history_detail, detail)) return;
    backend->state.history_error = failed;
    snprintf(backend->state.history_detail, sizeof(backend->state.history_detail), "%s", detail);
    ++backend->state.revision;
    if(failed) fprintf(stderr, "[meshtastic history] %s (%s)\n", detail, backend->history_path.c_str());
}

static void history_writer(mesh_backend * backend) {
    std::unique_lock<std::mutex> lock(backend->mutex);
    for(;;) {
        backend->history_changed.wait(lock, [&] {
            return backend->history_stop || backend->history_revision != backend->history_saved_revision;
        });
        if(backend->history_revision == backend->history_saved_revision) break;
        // Bound coalescing to 250 ms even during a long replay. Disk I/O never holds the UI/TCP mutex.
        if(!backend->history_stop)
            backend->history_changed.wait_for(lock, std::chrono::milliseconds(250), [&] { return backend->history_stop; });
        auto revision = backend->history_revision;
        std::vector<mesh_message_t> messages(backend->state.messages,
                                           backend->state.messages + backend->state.message_count);
        lock.unlock();
        bool written = false;
        try { written = mesh_history::save(backend->history_path, messages); }
        catch(const std::exception & error) { fprintf(stderr, "[meshtastic history] %s\n", error.what()); }
        lock.lock();
        if(written) {
            backend->history_saved_revision = revision;
            history_status_locked(backend, backend->history_load_warning,
                backend->history_load_warning ? "Damaged history was set aside. New messages are being saved." : "");
        } else history_status_locked(backend, true, "Chat history could not be saved. Check available storage and permissions.");
        if(backend->history_stop) {
            if(!written || backend->history_revision == backend->history_saved_revision) break;
        } else if(!written) {
            backend->history_changed.wait_for(lock, std::chrono::seconds(5), [&] { return backend->history_stop; });
        }
    }
}

static void stop_history_writer(mesh_backend * backend) {
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->history_stop = true;
        backend->history_changed.notify_one();
    }
    if(backend->history_worker.joinable()) backend->history_worker.join();
}

// Called before starting TCP, with the old TCP/storage workers already joined.
static void select_history(mesh_backend * backend, const mesh_config_t & config) {
    char config_path[512];
    std::string path = config_file_path(config_path, sizeof(config_path)) ? mesh_history::path_for(config_path, config) : "";
    if(path == backend->history_path && backend->state.history_generation) return;
    stop_history_writer(backend);
    std::lock_guard<std::mutex> guard(backend->mutex);
    backend->history_path = path;
    backend->focused_peer = 0;
    backend->history_stop = backend->history_load_warning = false;
    backend->history_revision = backend->history_saved_revision = 0;
    backend->state.message_count = backend->state.message_sequence = 0;
    memset(backend->state.messages, 0, sizeof(backend->state.messages));
    ++backend->state.history_generation;
    ++backend->state.revision;
    history_status_locked(backend, false, "");
    if(path.empty()) {
        history_status_locked(backend, true, "Chat history path is unavailable. Messages will not survive closing the app.");
        return;
    }
    std::vector<mesh_message_t> messages;
    auto loaded = mesh_history::load(path, messages);
    if(loaded == mesh_history::Load::error) {
        history_status_locked(backend, true, "Saved history could not be read. Saving is paused to protect the existing file.");
        return;
    }
    if(loaded == mesh_history::Load::invalid) {
        // Retain the original for recovery; never silently overwrite an unreadable history.
        std::error_code error;
        std::string backup = path + ".damaged-" + std::to_string(
            std::chrono::system_clock::now().time_since_epoch().count());
        std::filesystem::rename(path, backup, error);
        if(error) {
            history_status_locked(backend, true, "Damaged history could not be backed up. Saving is paused to protect it.");
            return;
        }
        backend->history_load_warning = true;
        history_status_locked(backend, true, "Damaged history was set aside. New messages will be saved separately.");
    }
    if(!messages.empty()) {
        std::copy(messages.begin(), messages.end(), backend->state.messages);
        backend->state.message_count = messages.size();
        backend->state.message_sequence = messages.back().sequence;
    }
    try { backend->history_worker = std::thread(history_writer, backend); }
    catch(...) { history_status_locked(backend, true, "Chat history saving could not start. Messages will not survive closing the app."); }
}

static bool save_persistent_config(const mesh_config_t & config) {
    char path[512];
    if(!config_file_path(path, sizeof(path))) return false;
    // The version-1 cache is line oriented. Refuse unrepresentable strings.
    for(const char * value : {config.host, config.name, config.short_name, config.channel, config.key})
        if(strpbrk(value, "\r\n")) return false;
    std::error_code error;
    auto parent = std::filesystem::path(path).parent_path();
    if(!parent.empty()) std::filesystem::create_directories(parent, error);
    if(error) return false;
    static std::atomic<unsigned> counter{0};
    char temporary[576];
#ifdef _WIN32
    const int pid = _getpid();
#else
    const int pid = int(getpid());
#endif
    snprintf(temporary, sizeof(temporary), "%s.%d.%u.tmp", path, pid, ++counter);
#ifdef _WIN32
    int fd = _open(temporary, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if(fd < 0) return false;
    FILE * file = _fdopen(fd, "w");
    if(!file) { _close(fd); remove(temporary); return false; }
#else
    int fd = open(temporary, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if(fd < 0) return false;
    FILE * file = fdopen(fd, "w");
    if(!file) { close(fd); remove(temporary); return false; }
#endif
    fprintf(file, "version=1\n");
    fprintf(file, "host=%s\nport=%u\n", config.host, config.port);
    fprintf(file, "region=%u\nmodem_preset=%u\nslot=%u\n", config.region, config.modem_preset, config.slot);
    fprintf(file, "frequency_offset=%.9g\noverride_frequency=%.9g\n", double(config.frequency_offset), double(config.override_frequency));
    fprintf(file, "hops=%u\npower=%d\ntx_enabled=%u\nrole=%u\n", config.hops, config.power, config.tx_enabled ? 1u : 0u, config.role);
    fprintf(file, "name=%s\nshort_name=%s\nchannel=%s\nkey=%s\n", config.name, config.short_name, config.channel, config.key);
    bool written = ferror(file) == 0;
    if(fflush(file) != 0) written = false;
#ifdef _WIN32
    if(_commit(fd) != 0) written = false;
#else
    if(fsync(fd) != 0) written = false;
#endif
    if(fclose(file) != 0) written = false;
    if(!written) { remove(temporary); return false; }
#ifdef _WIN32
    bool replaced = MoveFileExA(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    bool replaced = rename(temporary, path) == 0;
#endif
    if(!replaced) remove(temporary);
    return replaced;
}

template<typename T>
static bool read_cache_number(const std::string & text, T & result) {
    if(text.empty() || text[0] == '-') return false;
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    stream >> std::noskipws >> result;
    return !stream.fail() && stream.eof();
}

template<size_t N>
static bool read_cache_string(const std::string & text, char (&result)[N]) {
    if(text.size() >= N || text.find('\0') != std::string::npos) return false;
    memcpy(result, text.c_str(), text.size() + 1);
    return true;
}

static void load_persistent_config(mesh_config_t & config) {
    char path[512];
    if(!config_file_path(path, sizeof(path))) return;
    std::ifstream file(path);
    if(!file) return;
    std::map<std::string, std::string> fields;
    std::string line;
    while(std::getline(file, line)) {
        if(!line.empty() && line.back() == '\r') line.pop_back();
        size_t separator = line.find('=');
        if(separator == std::string::npos || line.size() > 256) return;
        if(!fields.emplace(line.substr(0, separator), line.substr(separator + 1)).second) return;
    }
    if(file.bad() || fields.size() != 16 || fields["version"] != "1") return;
    mesh_config_t restored{};
    unsigned tx = 0;
    // Offset is the only signed numeric field in the cache.
    std::istringstream offset(fields["frequency_offset"]);
    offset.imbue(std::locale::classic());
    offset >> std::noskipws >> restored.frequency_offset;
    if(offset.fail() || !offset.eof() ||
       !read_cache_number(fields["port"], restored.port) ||
       !read_cache_number(fields["region"], restored.region) ||
       !read_cache_number(fields["modem_preset"], restored.modem_preset) ||
       !read_cache_number(fields["slot"], restored.slot) ||
       !read_cache_number(fields["override_frequency"], restored.override_frequency) ||
       !read_cache_number(fields["hops"], restored.hops) ||
       !read_cache_number(fields["power"], restored.power) ||
       !read_cache_number(fields["tx_enabled"], tx) || tx > 1 ||
       !read_cache_number(fields["role"], restored.role) ||
       !read_cache_string(fields["host"], restored.host) ||
       !read_cache_string(fields["name"], restored.name) ||
       !read_cache_string(fields["short_name"], restored.short_name) ||
       !read_cache_string(fields["channel"], restored.channel) ||
       !read_cache_string(fields["key"], restored.key)) return;
    restored.tx_enabled = tx != 0;
    // UNSET is a valid device state, even though Apply requires a chosen region.
    mesh_config_t checked = restored;
    if(checked.region == 0) checked.region = 1;
    char error[160];
    if(fields.size() == 16 && mesh_config_validate(&checked, error, sizeof(error))) config = restored;
}

static bool same_float(float first, float second) {
    return std::fabs(double(first) - double(second)) < 0.0005;
}

static bool same_saved_config(const mesh_config_t & actual, const mesh_config_t & target) {
    return actual.region == target.region && actual.modem_preset == target.modem_preset &&
           actual.slot == target.slot && same_float(actual.frequency_offset, target.frequency_offset) &&
           same_float(actual.override_frequency, target.override_frequency) && actual.hops == target.hops &&
           actual.power == target.power && actual.tx_enabled == target.tx_enabled && actual.role == target.role &&
           strcmp(actual.name, target.name) == 0 && strcmp(actual.short_name, target.short_name) == 0 &&
           strcmp(actual.channel, target.channel) == 0 && strcmp(actual.key, target.key) == 0;
}

static void finish_apply_readback_locked(mesh_backend * backend) {
    const mesh_config_t & actual = backend->config;
    const mesh_config_t & target = backend->apply_target;
    const mesh_config_t & before = backend->apply_before;
    // Keep strict comparison for true mismatches. Only recognize normalization
    // documented by this firmware, and report it explicitly rather than verified.
    mesh_config_t normalized = target;
    if(actual.region == target.region && actual.power > 0 && actual.power <= 36 &&
       (target.power == 0 || (before.region != target.region && actual.power < target.power)))
        normalized.power = actual.power;
    if(before.region == 0 && target.region != 0 && actual.region == target.region &&
       !before.tx_enabled && !target.tx_enabled && actual.tx_enabled)
        normalized.tx_enabled = true;
    const bool exact = same_saved_config(actual, target);
    const bool adjusted = !exact && same_saved_config(actual, normalized);
    std::vector<std::string> changes;
    auto number = [&](const char * name, auto wanted, auto got) {
        if(wanted != got) changes.push_back(std::string(name) + " " + std::to_string(wanted) + " -> " + std::to_string(got));
    };
    number("Region", target.region, actual.region);
    number("Modem preset", target.modem_preset, actual.modem_preset);
    number("Channel number", target.slot, actual.slot);
    if(!same_float(target.frequency_offset, actual.frequency_offset)) changes.emplace_back("Frequency offset differs");
    if(!same_float(target.override_frequency, actual.override_frequency)) changes.emplace_back("Frequency override differs");
    number("Hop limit", target.hops, actual.hops);
    if(target.power != actual.power)
        changes.push_back("TX power " + (target.power == 0 ? std::string("Auto") : std::to_string(target.power)) +
                          " -> " + std::to_string(actual.power) + " dBm");
    if(target.tx_enabled != actual.tx_enabled)
        changes.push_back(std::string("Transmit ") + (target.tx_enabled ? "on -> off" : "off -> on"));
    number("Role", target.role, actual.role);
    if(strcmp(target.name, actual.name)) changes.emplace_back("Node name differs");
    if(strcmp(target.short_name, actual.short_name)) changes.emplace_back("Short name differs");
    if(strcmp(target.channel, actual.channel)) changes.emplace_back("Channel name differs");
    if(strcmp(target.key, actual.key)) changes.emplace_back("Channel key differs"); // Never log keys.
    std::string detail = exact ? "Configuration saved and verified" :
                         adjusted ? "Device applied with adjustments: " : "Device readback differs: ";
    for(size_t i = 0; i < changes.size(); ++i) {
        if(i) detail += "; ";
        detail += changes[i];
    }
    backend->apply_pending = false;
    backend->state.config_status = exact ? MESH_CONFIG_VERIFIED : adjusted ? MESH_CONFIG_ADJUSTED : MESH_CONFIG_MISMATCH;
    backend->state.error = !exact && !adjusted;
    snprintf(backend->state.config_detail, sizeof(backend->state.config_detail), "%s", detail.c_str());
    fprintf(stderr, "[meshtastic settings] %s\n", detail.c_str());
    notice(backend, "%s", backend->state.config_detail);
}

static void complete_config_sync_locked(mesh_backend * backend) {
    if(!backend->sync_requested || !backend->config_complete_seen || !backend->lora_seen ||
       !backend->device_seen || !backend->owner_seen || !backend->channel_seen || !backend->state.self) return;
    backend->sync_requested = false;
    backend->state.config_ready = true;
    backend->state.sync_ms = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - backend->sync_started).count());
    backend->state.last_connection_error[0] = 0;
    char detail[128];
    snprintf(detail, sizeof(detail), "Ready: TCP %u ms, settings %u ms", backend->state.connect_ms, backend->state.sync_ms);
    connection_detail_locked(backend, detail);
    ++backend->state.config_revision;
    backend->state.cache_error = !save_persistent_config(backend->config);
    finish_key_read_locked(backend);
    if(!backend->apply_pending) return;
    finish_apply_readback_locked(backend);
}

static uint32_t begin_config_sync_locked(mesh_backend * backend) {
    backend->lora_seen = backend->device_seen = backend->owner_seen = backend->channel_seen = false;
    backend->config_complete_seen = false;
    backend->sync_requested = true;
    backend->state.config_ready = false;
    memset(backend->state.channels, 0, sizeof(backend->state.channels));
    backend->node_users.clear();
    for(size_t i = 0; i < backend->state.node_count; ++i) backend->state.nodes[i].has_public_key = false;
    for(auto & exchange : backend->key_exchanges) exchange.key_seen = false;
    backend->sync_started = std::chrono::steady_clock::now();
    backend->sync_deadline = backend->sync_started + std::chrono::seconds(15);
    connection_detail_locked(backend, "TCP connected; reading device settings");
    // Avoid PhoneAPI's two reserved partial-sync values.
    ++backend->config_nonce;
    if(backend->config_nonce == 69420 || backend->config_nonce == kOnlyNodesNonce) backend->config_nonce = 69422;
    return backend->config_nonce;
}

static void begin_nodes_sync_locked(mesh_backend * backend) {
    const auto now = std::chrono::steady_clock::now();
    backend->nodes_sync_requested = true;
    backend->nodes_refresh_pending = false;
    backend->nodes_read_after = now + std::chrono::seconds(2);
    backend->nodes_sync_deadline = now + std::chrono::seconds(15);
}

struct Reader {
    const uint8_t * data = nullptr;
    size_t size = 0;
    size_t pos = 0;

    bool varint(uint64_t & value) {
        value = 0;
        for(unsigned shift = 0; shift < 64 && pos < size; shift += 7) {
            uint8_t byte = data[pos++];
            value |= uint64_t(byte & 0x7f) << shift;
            if(shift == 63 && byte > 1) return false;
            if(!(byte & 0x80)) return true;
        }
        return false;
    }
    bool field(uint32_t & number, uint8_t & wire) {
        uint64_t tag = 0;
        if(!varint(tag) || tag < 8 || tag > 0xffffffffu) return false;
        number = uint32_t(tag >> 3); wire = uint8_t(tag & 7); return number != 0;
    }
    bool fixed32(uint32_t & value) {
        if(pos + 4 > size) return false;
        value = uint32_t(data[pos]) | (uint32_t(data[pos + 1]) << 8) |
                (uint32_t(data[pos + 2]) << 16) | (uint32_t(data[pos + 3]) << 24);
        pos += 4; return true;
    }
    bool bytes(const uint8_t *& value, size_t & length) {
        uint64_t n = 0;
        if(!varint(n) || n > size - pos) return false;
        value = data + pos; length = size_t(n); pos += length; return true;
    }
    bool skip(uint8_t wire) {
        switch(wire) {
            case 0: { uint64_t ignored; return varint(ignored); }
            case 1:
                if(pos + 8 > size) return false;
                pos += 8;
                return true;
            case 2: { const uint8_t * ignored; size_t n; return bytes(ignored, n); }
            case 5:
                if(pos + 4 > size) return false;
                pos += 4;
                return true;
            default: return false;
        }
    }
};

struct Writer {
    std::vector<uint8_t> data;
    void raw_varint(uint64_t value) {
        while(value >= 0x80) { data.push_back(uint8_t(value) | 0x80); value >>= 7; }
        data.push_back(uint8_t(value));
    }
    void tag(uint32_t field, uint8_t wire) { raw_varint((uint64_t(field) << 3) | wire); }
    void varint(uint32_t field, uint64_t value) {
        tag(field, 0); raw_varint(value);
    }
    void fixed32(uint32_t field, uint32_t value) {
        tag(field, 5);
        for(unsigned i = 0; i < 4; ++i) data.push_back(uint8_t(value >> (i * 8)));
    }
    void bytes(uint32_t field, const uint8_t * value, size_t size) {
        if(size > 0x7fffffff) return;
        tag(field, 2); raw_varint(size);
        if(size) data.insert(data.end(), value, value + size);
    }
    void bytes(uint32_t field, const std::vector<uint8_t> & value) { bytes(field, value.data(), value.size()); }
};

static std::vector<uint8_t> data_message(const char * text) {
    Writer payload;
    payload.varint(1, 1); /* PortNum.TEXT_MESSAGE_APP */
    payload.bytes(2, reinterpret_cast<const uint8_t *>(text), strlen(text));
    return payload.data;
}

static std::vector<uint8_t> to_radio_packet(const char * text, uint32_t destination, uint32_t packet_id,
                                         unsigned channel, unsigned hop_limit) {
    std::vector<uint8_t> decoded = data_message(text);
    Writer packet;
    packet.fixed32(2, destination);
    packet.varint(3, channel);
    packet.bytes(4, decoded);
    packet.fixed32(6, packet_id); /* Keep queue status tied to this chat message. */
    packet.varint(9, hop_limit);
    // Meshtastic treats want_ack specially for broadcasts: this does not make
    // every node reply.  The sender listens for an implicit acknowledgement
    // when at least one relay rebroadcasts the flood.  Keep it enabled for
    // group messages so the UI can report that mesh-level confirmation.
    packet.varint(10, 1);
    Writer to_radio;
    to_radio.bytes(1, packet.data);
    return to_radio.data;
}

static std::vector<uint8_t> want_config(uint32_t nonce) {
    Writer request; request.varint(3, nonce);
    return request.data;
}

static std::vector<uint8_t> node_info_ping() {
    // Pinned v2.8.2.d5f1619 PhoneAPI/PacketAPI: heartbeat nonce=1 asks the
    // daemon to broadcast its own NodeInfo (including its key), wantReplies=true.
    // The daemon enforces its interactive 60-second floor and airtime limits.
    Writer heartbeat; heartbeat.varint(1, 1);
    Writer request; request.bytes(7, heartbeat.data);
    return request.data;
}

static bool base64_decode(const char * text, std::vector<uint8_t> & output) {
    output.clear();
    if(!text) return false;
    const size_t size = strlen(text);
    if(size == 0) return true;
    if(size % 4 != 0 || size > 44) return false;
    uint32_t accumulator = 0;
    unsigned bits = 0, padding = 0;
    for(size_t i = 0; i < size; ++i) {
        const unsigned char c = text[i];
        if(c == '=') { ++padding; continue; }
        if(padding) return false;
        int digit = c >= 'A' && c <= 'Z' ? c - 'A' :
                    c >= 'a' && c <= 'z' ? c - 'a' + 26 :
                    c >= '0' && c <= '9' ? c - '0' + 52 :
                    c == '+' ? 62 : c == '/' ? 63 : -1;
        if(digit < 0) return false;
        accumulator = (accumulator << 6) | unsigned(digit);
        bits += 6;
        if(bits >= 8) { bits -= 8; output.push_back(uint8_t(accumulator >> bits)); }
    }
    return padding <= 2 && bits == padding * 2 &&
           (accumulator & ((1u << bits) - 1)) == 0 && output.size() <= 32;
}

static void base64_encode(const uint8_t * bytes, size_t size, char * output, size_t capacity) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t out = 0;
    for(size_t i = 0; i < size && out + 4 < capacity; i += 3) {
        uint32_t value = uint32_t(bytes[i]) << 16;
        if(i + 1 < size) value |= uint32_t(bytes[i + 1]) << 8;
        if(i + 2 < size) value |= bytes[i + 2];
        output[out++] = alphabet[(value >> 18) & 63]; output[out++] = alphabet[(value >> 12) & 63];
        output[out++] = i + 1 < size ? alphabet[(value >> 6) & 63] : '=';
        output[out++] = i + 2 < size ? alphabet[value & 63] : '=';
    }
    if(capacity) output[std::min(out, capacity - 1)] = 0;
}

// Admin SET replaces the whole submessage in this firmware. Carry forward
// fields that the Radio form does not edit, including licensed mode and MQTT.
static std::vector<uint8_t> replace_proto_fields(const std::vector<uint8_t> & original,
                                               const Writer & replacement) {
    std::vector<uint32_t> replaced;
    Reader edits{replacement.data.data(), replacement.data.size()};
    while(edits.pos < edits.size) {
        uint32_t field; uint8_t wire;
        if(!edits.field(field, wire) || !edits.skip(wire)) return {};
        replaced.push_back(field);
    }
    std::vector<uint8_t> result;
    Reader reader{original.data(), original.size()};
    while(reader.pos < reader.size) {
        size_t begin = reader.pos;
        uint32_t field; uint8_t wire;
        if(!reader.field(field, wire) || !reader.skip(wire)) return {};
        if(std::find(replaced.begin(), replaced.end(), field) == replaced.end())
            result.insert(result.end(), original.begin() + begin, original.begin() + reader.pos);
    }
    result.insert(result.end(), replacement.data.begin(), replacement.data.end());
    return result;
}

static bool same_lora_config(const mesh_config_t & a, const mesh_config_t & b) {
    return a.region == b.region && a.modem_preset == b.modem_preset && a.slot == b.slot &&
           same_float(a.frequency_offset, b.frequency_offset) && same_float(a.override_frequency, b.override_frequency) &&
           a.hops == b.hops && a.power == b.power && a.tx_enabled == b.tx_enabled;
}

static std::vector<uint8_t> admin_set_lora_config(const mesh_backend * backend, const mesh_config_t & config) {
    Writer lora;
    if(config.modem_preset != backend->config.modem_preset) lora.varint(1, 1);
    lora.varint(2, config.modem_preset);
    uint32_t offset_bits = 0, override_bits = 0;
    memcpy(&offset_bits, &config.frequency_offset, sizeof(offset_bits));
    memcpy(&override_bits, &config.override_frequency, sizeof(override_bits));
    lora.fixed32(6, offset_bits);
    lora.varint(7, config.region);
    lora.varint(8, config.hops);
    lora.varint(9, config.tx_enabled ? 1 : 0);
    lora.varint(10, uint32_t(config.power));
    lora.varint(11, config.slot);
    lora.fixed32(14, override_bits);
    Writer cfg; cfg.bytes(6, replace_proto_fields(backend->lora_proto, lora));
    Writer admin; admin.bytes(34, cfg.data);
    return admin.data;
}

static std::vector<uint8_t> admin_set_device_config(const mesh_backend * backend, const mesh_config_t & config) {
    Writer device; device.varint(1, config.role);
    Writer cfg; cfg.bytes(1, replace_proto_fields(backend->device_proto, device));
    Writer admin; admin.bytes(34, cfg.data);
    return admin.data;
}

static std::vector<uint8_t> admin_set_owner(const mesh_backend * backend, const mesh_config_t & config) {
    Writer owner;
    owner.bytes(2, reinterpret_cast<const uint8_t *>(config.name), strlen(config.name));
    owner.bytes(3, reinterpret_cast<const uint8_t *>(config.short_name), strlen(config.short_name));
    Writer admin; admin.bytes(32, replace_proto_fields(backend->owner_proto, owner));
    return admin.data;
}

static std::vector<uint8_t> admin_set_channel(const mesh_backend * backend, const mesh_config_t & config) {
    std::vector<uint8_t> key; base64_decode(config.key, key);
    Writer settings; settings.bytes(2, key);
    settings.bytes(3, reinterpret_cast<const uint8_t *>(config.channel), strlen(config.channel));
    Writer channel;
    channel.varint(1, backend->primary_channel);
    channel.bytes(2, replace_proto_fields(backend->channel_proto, settings));
    channel.varint(3, 1);
    Writer admin; admin.bytes(33, channel.data);
    return admin.data;
}

static std::vector<uint8_t> to_radio_admin(const std::vector<uint8_t> & admin, uint32_t destination) {
    Writer data; data.varint(1, 6); /* PortNum.ADMIN_APP */ data.bytes(2, admin);
    Writer packet; packet.fixed32(2, destination); packet.bytes(4, data.data); packet.varint(9, 3);
    /* Local Admin packets do not need a mesh ACK.  The API queue status is
     * already returned by meshtasticd; asking for a routing ACK only creates
     * extra PortNum.ROUTING_APP traffic while applying settings. */
    Writer to_radio; to_radio.bytes(1, packet.data); return to_radio.data;
}

static std::vector<uint8_t> frame(const std::vector<uint8_t> & payload) {
    std::vector<uint8_t> output;
    if(payload.size() > kMaxFramePayload) return output;
    output.reserve(payload.size() + 4);
    output.push_back(kFrameMagic0); output.push_back(kFrameMagic1);
    /* Meshtastic StreamAPI frames the protobuf with a big-endian length. */
    output.push_back(uint8_t(payload.size() >> 8)); output.push_back(uint8_t(payload.size()));
    output.insert(output.end(), payload.begin(), payload.end());
    return output;
}

static bool send_all(socket_t socket, const std::vector<uint8_t> & bytes) {
    size_t offset = 0;
    while(offset < bytes.size()) {
#ifdef _WIN32
        int count = send(socket, reinterpret_cast<const char *>(bytes.data() + offset), int(bytes.size() - offset), 0);
#else
#ifdef MSG_NOSIGNAL
        ssize_t count = send(socket, bytes.data() + offset, bytes.size() - offset, MSG_NOSIGNAL);
#else
        ssize_t count = send(socket, bytes.data() + offset, bytes.size() - offset, 0);
#endif
#endif
        if(count < 0) {
#ifdef _WIN32
            if(socket_error() == WSAEINTR) continue;
#else
            if(errno == EINTR) continue;
#endif
        }
        if(count <= 0) return false;
        offset += size_t(count);
    }
    return true;
}

static bool send_frame(socket_t socket, const std::vector<uint8_t> & payload) {
    const std::vector<uint8_t> bytes = frame(payload);
    /* An empty result means the protobuf exceeded StreamAPI's 512-byte cap. */
    return !bytes.empty() && send_all(socket, bytes);
}

static std::string socket_message(const char * prefix, int code) {
    char buffer[96];
    snprintf(buffer, sizeof(buffer), "%s (%d)", prefix, code);
    return buffer;
}

static int wait_readable(socket_t socket, int milliseconds) {
    fd_set read_set; FD_ZERO(&read_set); FD_SET(socket, &read_set);
    timeval timeout{milliseconds / 1000, (milliseconds % 1000) * 1000};
    return select(int(socket) + 1, &read_set, nullptr, nullptr, &timeout);
}

static socket_t connect_tcp(const char * host, unsigned port, std::string & error) {
#ifdef _WIN32
    static std::once_flag winsock_once;
    std::call_once(winsock_once, [] { WSADATA data; WSAStartup(MAKEWORD(2, 2), &data); });
#endif
    char port_text[16]; snprintf(port_text, sizeof(port_text), "%u", port);
    addrinfo hints{}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
    addrinfo * addresses = nullptr;
    int result = getaddrinfo(host, port_text, &hints, &addresses);
    if(result != 0) { error = "Failed to resolve meshtasticd host"; return kInvalidSocket; }
    socket_t connected = kInvalidSocket;
    error = "No usable TCP address for meshtasticd";
    for(addrinfo * item = addresses; item; item = item->ai_next) {
        socket_t candidate = socket(item->ai_family, item->ai_socktype, item->ai_protocol);
        if(candidate == kInvalidSocket) { error = socket_message("Cannot create TCP socket", socket_error()); continue; }
#ifdef _WIN32
        u_long nonblocking = 1; ioctlsocket(candidate, FIONBIO, &nonblocking);
#else
        int flags = fcntl(candidate, F_GETFL, 0); fcntl(candidate, F_SETFL, flags | O_NONBLOCK);
#endif
        int status = connect(candidate, item->ai_addr, int(item->ai_addrlen));
        if(status != 0 && !would_block(socket_error())) {
            error = socket_message("TCP connection failed", socket_error()); close_socket(candidate); continue;
        }
        fd_set write_set, error_set; FD_ZERO(&write_set); FD_SET(candidate, &write_set);
        FD_ZERO(&error_set); FD_SET(candidate, &error_set);
        /* The default endpoint is localhost. A short connect timeout keeps a
         * stale address from making the UI look hung; run() retries below. */
        timeval timeout{1, 0};
        status = select(int(candidate) + 1, nullptr, &write_set, &error_set, &timeout);
        if(status <= 0) {
            error = status == 0 ? "TCP connection timed out" : socket_message("TCP connect wait failed", socket_error());
            close_socket(candidate); continue;
        }
        int socket_status = 0;
#ifdef _WIN32
        int length = sizeof(socket_status);
#else
        socklen_t length = sizeof(socket_status);
#endif
        if(getsockopt(candidate, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&socket_status), &length) != 0) {
            error = socket_message("Cannot read TCP connection result", socket_error()); close_socket(candidate); continue;
        }
        if(socket_status != 0) {
#ifdef _WIN32
            bool refused = socket_status == WSAECONNREFUSED;
#else
            bool refused = socket_status == ECONNREFUSED;
#endif
            error = socket_message(refused ? "Connection refused; meshtasticd is not accepting connections" : "TCP connection failed", socket_status);
            close_socket(candidate); continue;
        }
#ifdef _WIN32
        nonblocking = 0; ioctlsocket(candidate, FIONBIO, &nonblocking);
        DWORD send_timeout = 2000;
#else
        fcntl(candidate, F_SETFL, flags);
        timeval send_timeout{2, 0};
#endif
        setsockopt(candidate, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&send_timeout), sizeof(send_timeout));
        connected = candidate; break;
    }
    freeaddrinfo(addresses);
    return connected;
}

static bool parse_user(const uint8_t * data, size_t size, char * name, size_t name_size,
                       char * short_name, size_t short_size, unsigned * role, mesh_node_t * identity = nullptr) {
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return false;
        const uint8_t * value; size_t length;
        if((field == 2 || field == 3) && wire == 2 && reader.bytes(value, length)) {
            char * output = field == 2 ? name : short_name;
            size_t capacity = field == 2 ? name_size : short_size;
            if(length >= capacity) length = capacity - 1;
            memcpy(output, value, length); output[length] = 0;
        } else if(field == 6 && identity) {
            uint64_t licensed;
            if(wire != 0 || !reader.varint(licensed)) return false;
            identity->is_licensed = licensed != 0;
        } else if(field == 8 && identity) {
            if(wire != 2 || !reader.bytes(value, length) || (length != 0 && length != 32)) return false;
            memset(identity->public_key, 0, sizeof(identity->public_key));
            if(length) memcpy(identity->public_key, value, length);
            identity->has_public_key = length == 32 &&
                std::any_of(value, value + length, [](uint8_t byte) { return byte != 0; });
        } else if(field == 7 && wire == 0 && role) {
            uint64_t value_number;
            if(!reader.varint(value_number)) return false;
            *role = unsigned(value_number);
        } else if(!reader.skip(wire)) return false;
    }
    return true;
}

static void parse_position(const uint8_t * data, size_t size, mesh_node_t & node) {
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return;
        uint32_t value;
        if((field == 1 || field == 2) && wire == 5 && reader.fixed32(value)) {
            if(field == 1) {
                node.latitude = int32_t(value);
            } else {
                node.longitude = int32_t(value);
            }
            node.position = true;
        } else if(!reader.skip(wire)) return;
    }
}

static void parse_metrics(const uint8_t * data, size_t size, mesh_node_t & node) {
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return;
        uint64_t value;
        if(field == 1 && wire == 0 && reader.varint(value)) node.battery = int(value);
        else if(field == 2 && wire == 5) { uint32_t bits; if(!reader.fixed32(bits)) return; memcpy(&node.voltage, &bits, 4); }
        else if(!reader.skip(wire)) return;
    }
}

static bool default_owner_identity(const std::vector<uint8_t> & user, const mesh_config_t & config, uint32_t self) {
    if(!self || self == kBroadcast) return false;
    const uint8_t * mac = nullptr;
    bool licensed = false;
    Reader reader{user.data(), user.size()};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire;
        if(!reader.field(field, wire)) return false;
        if(field == 4) {
            size_t size;
            if(wire != 2 || !reader.bytes(mac, size) || size != 6) return false;
        } else if(field == 6) {
            uint64_t value;
            if(wire != 0 || !reader.varint(value)) return false;
            licensed = value != 0;
        } else if(!reader.skip(wire)) return false;
    }
    if(licensed) return false; // Preserve call signs and other licensed-station identity.
    if(!config.name[0] && !config.short_name[0]) return true;
    if(!strcmp(config.name, "Meshtastic node") && !strcmp(config.short_name, "MESH")) return true;
    auto matches = [&](unsigned suffix) {
        char name[40], short_name[5];
        snprintf(short_name, sizeof(short_name), "%04x", suffix & 0xffffu);
        snprintf(name, sizeof(name), "Meshtastic %s", short_name);
        return !strcmp(config.name, name) && !strcmp(config.short_name, short_name);
    };
    if(matches(self)) return true;
    // The daemon may have named the owner from MAC before assigning its final
    // public-key-based NodeNum. Require BOTH exact default names and its own MAC.
    return mac && std::any_of(mac, mac + 6, [](uint8_t b) { return b != 0; }) &&
           matches((unsigned(mac[4]) << 8) | mac[5]);
}

static void update_self_config_locked(mesh_backend * backend) {
    auto user = backend->node_users.find(backend->state.self);
    if(user == backend->node_users.end()) return;
    mesh_config_t config = backend->config;
    config.name[0] = config.short_name[0] = 0;
    if(!parse_user(user->second.data(), user->second.size(), config.name, sizeof(config.name),
                   config.short_name, sizeof(config.short_name), nullptr)) return;
    backend->config = config;
    backend->state.identity_default = default_owner_identity(user->second, config, backend->state.self);
    backend->owner_proto = user->second;
    backend->owner_seen = true;
    complete_config_sync_locked(backend);
}

static void parse_node(const uint8_t * data, size_t size, mesh_backend * backend) {
    mesh_snapshot_t & state = backend->state;
    mesh_node_t node{}; node.battery = -1;
    const uint8_t * user = nullptr; size_t user_size = 0;
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return;
        uint64_t number;
        const uint8_t * value; size_t length;
        if(field == 1 && wire == 0 && reader.varint(number)) node.id = uint32_t(number);
        else if(field == 2 && wire == 2 && reader.bytes(value, length)) {
            if(!parse_user(value, length, node.name, sizeof(node.name), node.short_name, sizeof(node.short_name), &node.role, &node)) return;
            user = value; user_size = length;
        }
        else if(field == 3 && wire == 2 && reader.bytes(value, length)) parse_position(value, length, node);
        else if(field == 4 && wire == 5) {
            uint32_t bits;
            if(!reader.fixed32(bits)) return;
            memcpy(&node.snr, &bits, 4);
            node.has_snr = std::isfinite(node.snr);
        }
        else if(field == 5 && wire == 5) { uint32_t value32; if(!reader.fixed32(value32)) return; node.last_heard = value32; }
        else if(field == 6 && wire == 2 && reader.bytes(value, length)) parse_metrics(value, length, node);
        else if(field == 7 && wire == 0 && reader.varint(number)) node.channel = unsigned(number);
        else if(field == 8 && wire == 0 && reader.varint(number)) node.via_mqtt = number != 0;
        else if(field == 9 && wire == 0 && reader.varint(number)) { node.hops_away = unsigned(number); node.has_hops = true; }
        else if(!reader.skip(wire)) return;
    }
    if(!node.id) return;
    if(user && (backend->sync_requested || backend->nodes_sync_requested)) {
        if(backend->node_users.size() < MESH_NODES_MAX || node.id == state.self)
            backend->node_users[node.id] = std::vector<uint8_t>(user, user + user_size);
        const mesh_config_t previous = backend->config;
        update_self_config_locked(backend);
        if(backend->nodes_sync_requested && (strcmp(previous.name, backend->config.name) ||
                                             strcmp(previous.short_name, backend->config.short_name))) {
            ++state.config_revision;
            state.cache_error = !save_persistent_config(backend->config);
        }
    }
    size_t index = 0; while(index < state.node_count && state.nodes[index].id != node.id) ++index;
    if(index < state.node_count && !user) {
        node.has_public_key = state.nodes[index].has_public_key;
        node.is_licensed = state.nodes[index].is_licensed;
        memcpy(node.public_key, state.nodes[index].public_key, sizeof(node.public_key));
    }
    if(user) for(auto & exchange : backend->key_exchanges)
        if(exchange.peer == node.id) exchange.key_seen = node.has_public_key;
    if(index < state.node_count && node.last_heard && node.last_heard == state.nodes[index].last_heard && !node.via_mqtt) {
        // NodeInfo has no RSSI field. Retain a packet measurement only when
        // this record refers to the same reception, not a later sighting.
        const mesh_node_t & previous = state.nodes[index];
        node.rssi = previous.rssi;
        node.has_rssi = previous.has_rssi;
        if(!node.has_snr) { node.snr = previous.snr; node.has_snr = previous.has_snr; }
    }
    if(index == state.node_count) {
        if(state.node_count == MESH_NODES_MAX) {
            index = size_t(std::min_element(state.nodes, state.nodes + state.node_count,
                [](const mesh_node_t & a, const mesh_node_t & b) { return a.last_heard < b.last_heard; }) - state.nodes);
        } else ++state.node_count;
    }
    if(node.via_mqtt) node.has_rssi = node.has_snr = false;
    state.nodes[index] = node;
}

static void publish_key_states_locked(mesh_backend * backend) {
    mesh_key_exchange_t states[MESH_KEY_EXCHANGES_MAX]{};
    for(size_t i = 0; i < backend->key_exchanges.size(); ++i)
        states[i] = {backend->key_exchanges[i].peer, backend->key_exchanges[i].status};
    if(backend->state.key_exchange_count == backend->key_exchanges.size() &&
       !memcmp(states, backend->state.key_exchanges, sizeof(states))) return;
    backend->state.key_exchange_count = backend->key_exchanges.size();
    memcpy(backend->state.key_exchanges, states, sizeof(states));
    ++backend->state.revision;
}

static bool local_licensed_locked(const mesh_backend * backend) {
    for(size_t i = 0; i < backend->state.node_count; ++i)
        if(backend->state.nodes[i].id == backend->state.self) return backend->state.nodes[i].is_licensed;
    return false;
}

static void prepare_private_announcement_locked(mesh_backend * backend, uint32_t peer) {
    if(!peer || peer == kBroadcast || peer == backend->state.self || backend->private_announce_started ||
       local_licensed_locked(backend)) return;
    // Knowing their key says nothing about whether they know ours. Ordinary
    // NodeInfo replies in the pinned firmware can be suppressed for hours, so
    // entering a DM must also publish our own identity via its existing API.
    // The first request may fall inside the daemon's 60s send cooldown. Allow
    // one later attempt, shared by all DMs in this connection, never per text.
    backend->private_announce_started = true;
    backend->private_announces_remaining = 2;
    backend->private_announce_after = {};
}

static bool peer_key_ready_locked(const mesh_backend * backend, uint32_t peer) {
    if(peer == kBroadcast || local_licensed_locked(backend)) return true;
    for(const auto & exchange : backend->key_exchanges)
        if(exchange.peer == peer && exchange.key_seen) return true;
    for(size_t i = 0; i < backend->state.node_count; ++i)
        if(backend->state.nodes[i].id == peer) return backend->state.nodes[i].has_public_key;
    return false;
}

static bool request_peer_key_locked(mesh_backend * backend, uint32_t peer, bool retry) {
    if(!peer || peer == kBroadcast || peer == backend->state.self) return false;
    if(peer_key_ready_locked(backend, peer)) return true;
    auto found = std::find_if(backend->key_exchanges.begin(), backend->key_exchanges.end(),
                            [peer](const auto & e) { return e.peer == peer; });
    if(found != backend->key_exchanges.end()) {
        if(found->status == MESH_KEY_CHECKING || found->status == MESH_KEY_WAITING) return true;
        if(found->status == MESH_KEY_TIMEOUT && !retry) return false;
    } else {
        if(backend->key_exchanges.size() == MESH_KEY_EXCHANGES_MAX) {
            auto disposable = std::find_if(backend->key_exchanges.begin(), backend->key_exchanges.end(),
                [&](const auto & e) { return e.peer != backend->focused_peer &&
                    (e.status == MESH_KEY_READY || e.status == MESH_KEY_TIMEOUT); });
            if(disposable == backend->key_exchanges.end()) return false;
            backend->key_exchanges.erase(disposable);
        }
        backend->key_exchanges.emplace_back(); found = backend->key_exchanges.end() - 1;
    }
    *found = {peer, MESH_KEY_CHECKING, false, std::chrono::steady_clock::now() + std::chrono::seconds(90)};
    backend->key_poll_after = {}; // Read the daemon's authoritative DB before using airtime.
    publish_key_states_locked(backend);
    return true;
}

static void finish_key_read_locked(mesh_backend * backend) {
    for(auto & exchange : backend->key_exchanges)
        if(exchange.status == MESH_KEY_CHECKING) exchange.status = MESH_KEY_WAITING;
    publish_key_states_locked(backend);
}

static void update_peer_keys_locked(mesh_backend * backend) {
    if(!backend->state.config_ready || backend->apply_pending || backend->stop.load()) return;
    if(backend->focused_peer) {
        prepare_private_announcement_locked(backend, backend->focused_peer);
        request_peer_key_locked(backend, backend->focused_peer, false);
    }
    const auto now = std::chrono::steady_clock::now();
    for(auto & exchange : backend->key_exchanges) {
        if((exchange.status == MESH_KEY_CHECKING || exchange.status == MESH_KEY_WAITING) && now >= exchange.deadline) {
            exchange.status = MESH_KEY_TIMEOUT;
            notice(backend, "Peer key unavailable. No waiting messages were sent. Check the peer, then retry.");
        } else if(peer_key_ready_locked(backend, exchange.peer)) exchange.status = MESH_KEY_READY;
    }
    for(auto pending = backend->key_waiting_texts.begin(); pending != backend->key_waiting_texts.end();) {
        auto exchange = std::find_if(backend->key_exchanges.begin(), backend->key_exchanges.end(),
                                    [&](const auto & e) { return e.peer == pending->destination; });
        bool expired = exchange == backend->key_exchanges.end() || exchange->status == MESH_KEY_TIMEOUT;
        bool ready = !expired && peer_key_ready_locked(backend, pending->destination);
        if(!ready && !expired) { ++pending; continue; }
        for(size_t i = 0; i < backend->state.message_count; ++i) {
            auto & message = backend->state.messages[i];
            if(message.id != pending->ticket || message.delivery != MESH_WAITING_KEY) continue;
            message.delivery = ready ? MESH_QUEUED : MESH_NOT_SENT;
            if(ready) backend->commands.push_back(std::move(*pending));
            history_dirty_locked(backend); ++backend->state.revision;
            break;
        }
        pending = backend->key_waiting_texts.erase(pending);
    }
    publish_key_states_locked(backend);
}

static bool parse_lora_config(const uint8_t * data, size_t size, mesh_config_t & config) {
    // proto3 omits zero/false fields. Each received LoRa message replaces
    // those values, including a return to LONG_FAST, automatic slot or TX off.
    config.modem_preset = config.region = config.hops = config.slot = 0;
    config.power = 0; config.tx_enabled = false;
    config.frequency_offset = config.override_frequency = 0;
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire;
        if(!reader.field(field, wire)) return false;
        if(field == 6 || field == 14) {
            uint32_t bits;
            if(wire != 5 || !reader.fixed32(bits)) return false;
            float value; memcpy(&value, &bits, sizeof(bits));
            if(!std::isfinite(value)) return false;
            if(field == 6) config.frequency_offset = value;
            else config.override_frequency = value;
        } else if(field == 2 || (field >= 7 && field <= 11)) {
            uint64_t value;
            if(wire != 0 || !reader.varint(value)) return false;
            switch(field) {
                case 2: config.modem_preset = unsigned(value); break;
                case 7: config.region = unsigned(value); break;
                case 8: config.hops = unsigned(value); break;
                case 9: config.tx_enabled = value != 0; break;
                case 10: config.power = int32_t(value); break;
                case 11: config.slot = unsigned(value); break;
            }
        } else if(!reader.skip(wire)) return false;
    }
    return true;
}

static bool parse_device_config(const uint8_t * data, size_t size, mesh_config_t & config) {
    config.role = 0;
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire;
        if(!reader.field(field, wire)) return false;
        if(field == 1) {
            uint64_t value;
            if(wire != 0 || !reader.varint(value)) return false;
            config.role = unsigned(value);
        } else if(!reader.skip(wire)) return false;
    }
    return true;
}

static void parse_config(const uint8_t * data, size_t size, mesh_backend * backend) {
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(!backend->sync_requested) return;
    mesh_config_t config = backend->config;
    bool device_seen = false, lora_seen = false;
    std::vector<uint8_t> device_proto, lora_proto;
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire;
        if(!reader.field(field, wire)) return;
        const uint8_t * nested; size_t nested_size;
        if(field == 1 || field == 6) {
            if(wire != 2 || !reader.bytes(nested, nested_size)) return;
            if(field == 1) {
                if(!parse_device_config(nested, nested_size, config)) return;
                device_proto.assign(nested, nested + nested_size);
                device_seen = true;
            } else {
                if(!parse_lora_config(nested, nested_size, config)) return;
                lora_proto.assign(nested, nested + nested_size);
                lora_seen = true;
            }
        } else if(!reader.skip(wire)) return;
    }
    if(device_seen) {
        backend->device_proto = std::move(device_proto);
        backend->device_seen = true;
    }
    if(lora_seen) {
        backend->lora_proto = std::move(lora_proto);
        backend->lora_seen = true;
    }
    backend->config = config;
    complete_config_sync_locked(backend);
}

static bool parse_channel_settings(const uint8_t * data, size_t size, mesh_config_t & config) {
    config.key[0] = config.channel[0] = 0;
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire;
        if(!reader.field(field, wire)) return false;
        const uint8_t * value; size_t length;
        if(field == 2 || field == 3) {
            if(wire != 2 || !reader.bytes(value, length)) return false;
            if(field == 2) {
                if(length > 32) return false;
                base64_encode(value, length, config.key, sizeof(config.key));
            } else {
                if(length >= sizeof(config.channel)) return false;
                memcpy(config.channel, value, length); config.channel[length] = 0;
            }
        } else if(!reader.skip(wire)) return false;
    }
    return true;
}

static void parse_channel(const uint8_t * data, size_t size, mesh_backend * backend) {
    Reader reader{data, size}; uint64_t index = 0, role = 0;
    const uint8_t * settings = nullptr; size_t settings_size = 0;
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return;
        if(field == 1 && wire == 0) { if(!reader.varint(index)) return; }
        else if(field == 2 && wire == 2) { if(!reader.bytes(settings, settings_size)) return; }
        else if(field == 3 && wire == 0) { if(!reader.varint(role)) return; }
        else if(!reader.skip(wire)) return;
    }
    if(index >= MESH_CHANNELS_MAX || !settings) return;
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(!backend->sync_requested) return;
    mesh_config_t config = backend->config;
    if(!parse_channel_settings(settings, settings_size, config)) return;
    mesh_channel_t & channel = backend->state.channels[index];
    channel.enabled = role == 1 || role == 2;
    snprintf(channel.name, sizeof(channel.name), "%s", config.channel);
    if(role != 1) return;
    backend->config = config;
    backend->primary_channel = unsigned(index);
    backend->state.primary_channel = unsigned(index);
    backend->channel_proto.assign(settings, settings + settings_size);
    backend->channel_seen = true;
    complete_config_sync_locked(backend);
}

static bool parse_data(const uint8_t * data, size_t size, uint32_t & port,
                       const uint8_t *& payload, size_t & payload_size, uint32_t & request_id) {
    Reader reader{data, size}; port = 0; payload = nullptr; payload_size = 0;
    request_id = 0;
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return false;
        uint64_t value; const uint8_t * bytes; size_t length;
        if(field == 1 && wire == 0 && reader.varint(value)) port = uint32_t(value);
        else if(field == 2 && wire == 2 && reader.bytes(bytes, length)) { payload = bytes; payload_size = length; }
        else if(field == 6) { if(wire != 5 || !reader.fixed32(request_id)) return false; }
        else if(!reader.skip(wire)) return false;
    }
    return true;
}

static void parse_routing_locked(const uint8_t * data, size_t size, mesh_backend * backend,
                                 uint32_t from, uint32_t to, uint32_t request_id, unsigned proof) {
    if(!backend->state.self || to != backend->state.self || !from || !request_id) return;
    Reader reader{data, size};
    uint32_t error = 0;
    bool has_error = false;
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; uint64_t value;
        if(!reader.field(field, wire)) return;
        if(field == 3) {
            if(wire != 0 || !reader.varint(value) || value > UINT32_MAX) return;
            error = uint32_t(value); has_error = true;
        } else if(field == 1 || field == 2) {
            if(wire != 2 || !reader.skip(wire)) return;
            has_error = false; // Routing is a oneof; route discovery is not an ACK.
        } else if(!reader.skip(wire)) return;
    }
    if(!has_error || proof >= 2) return; // Never trust an invalid/unverifiable proof.
    for(size_t i = 0; i < backend->state.message_count; ++i) {
        mesh_message_t & message = backend->state.messages[i];
        if(message.id != request_id || message.from != backend->state.self ||
           message.delivery == MESH_RECEIVED || message.delivery == MESH_ACKNOWLEDGED ||
           message.delivery == MESH_WAITING_KEY || message.delivery == MESH_NOT_SENT) continue;
        if(error) {
            // Local send failures are FROM OUR NODE, not from the addressee.
            if(from != backend->state.self && message.to != kBroadcast && from != message.to) return;
            if(message.delivery == MESH_FAILED && message.routing_error == error) return;
            message.delivery = MESH_FAILED;
            message.routing_error = error;
            backend->state.error = true;
            if(error == 39) {
                for(size_t n = 0; n < backend->state.node_count; ++n)
                    if(backend->state.nodes[n].id == message.to) backend->state.nodes[n].has_public_key = false;
                for(auto & exchange : backend->key_exchanges)
                    if(exchange.peer == message.to) exchange.key_seen = false;
                request_peer_key_locked(backend, message.to, true);
                notice(backend, "Peer public key missing. Getting it automatically; retry this message when ready.");
            } else if(error == 35) {
                backend->publish_key_pending = true;
                notice(backend, "Peer cannot decrypt. Node info exchange requested automatically; retry after exchange.");
            }
            else if(error == 5)
                notice(backend, "Retry limit reached without confirmation. Delivery is unknown.");
            else notice(backend, "Message failed: routing error %u", error);
        } else {
            // For a direct message, only the addressed peer may acknowledge it.
            // For a broadcast, the daemon generates an implicit ACK LOCALLY
            // after hearing a relay rebroadcast our packet. Its from/to are
            // both self; relay_node (when present) identifies the relay. This
            // is a Routing success, distinct from QueueStatus acceptance, and
            // must not be rejected for its local source. Neither ACK means read.
            if((message.to != kBroadcast && from != message.to) ||
               message.delivery == MESH_FAILED) return;
            if(message.delivery != MESH_SENT) ++backend->state.tx;
            message.delivery = MESH_ACKNOWLEDGED;
            backend->state.error = false;
            notice(backend, message.to == kBroadcast ? "Mesh relay acknowledged the broadcast" :
                   "Peer acknowledged the message");
        }
        backend->message_deadlines.erase(request_id);
        history_dirty_locked(backend);
        return;
    }
}

static bool append_message(mesh_snapshot_t & state, uint32_t from, uint32_t timestamp,
                           const char * text, size_t length, mesh_delivery_t delivery,
                           uint32_t message_id, uint32_t to, unsigned channel) {
    if(length > MESH_RX_TEXT_MAX) length = MESH_RX_TEXT_MAX;
    if(state.message_count == MESH_MESSAGES_MAX) {
        size_t oldest = 0;
        while(oldest < state.message_count && (state.messages[oldest].delivery == MESH_QUEUED ||
                                               state.messages[oldest].delivery == MESH_WAITING_KEY)) ++oldest;
        if(oldest == state.message_count) return false;
        memmove(state.messages + oldest, state.messages + oldest + 1,
                (MESH_MESSAGES_MAX - oldest - 1) * sizeof(state.messages[0]));
        --state.message_count;
    }
    mesh_message_t & message = state.messages[state.message_count++];
    memset(&message, 0, sizeof(message)); message.from = from; message.timestamp = timestamp;
    message.id = message_id ? message_id : ++state.revision; message.delivery = delivery;
    message.to = to; message.channel = channel; message.sequence = ++state.message_sequence;
    memcpy(message.text, text, length); message.text[length] = 0;
    return true;
}

static bool next_message_id_locked(const mesh_backend * backend, uint32_t & id) {
    // The daemon and peers retain duplicate history across app restarts. A
    // counter starting at one reuses on-air IDs and can produce ACKs without
    // a new text delivery. Use system randomness, independent of wall time.
    try {
        std::random_device entropy;
        std::uniform_int_distribution<uint32_t> distribution(1, UINT32_MAX);
        for(unsigned attempt = 0; attempt < 16; ++attempt) {
            const uint32_t candidate = distribution(entropy);
            const auto & state = backend->state;
            const bool used = std::any_of(state.messages, state.messages + state.message_count,
                [candidate](const mesh_message_t & message) { return message.id == candidate; });
            if(!used) { id = candidate; return true; }
        }
    } catch(const std::exception & error) {
        fprintf(stderr, "[meshtastic message] Cannot generate packet ID: %s\n", error.what());
    }
    return false;
}

static void parse_packet(const uint8_t * data, size_t size, mesh_backend * backend) {
    uint32_t from = 0, to = 0, packet_id = 0, rx_time = 0;
    unsigned channel = 0, ack_proof = 0;
    float snr = 0, rssi = 0; const uint8_t * decoded = nullptr; size_t decoded_size = 0;
    bool has_rssi = false, has_snr = false, via_mqtt = false;
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return;
        uint32_t fixed; const uint8_t * value; size_t length;
        if(field == 1 && wire == 5 && reader.fixed32(fixed)) from = fixed;
        else if(field == 2 && wire == 5 && reader.fixed32(fixed)) to = fixed;
        else if(field == 3 && wire == 0) {
            uint64_t v; if(!reader.varint(v) || v >= MESH_CHANNELS_MAX) return;
            channel = unsigned(v);
        }
        else if(field == 4 && wire == 2 && reader.bytes(value, length)) { decoded = value; decoded_size = length; }
        else if(field == 6 && wire == 5 && reader.fixed32(fixed)) packet_id = fixed;
        else if(field == 7 && wire == 5 && reader.fixed32(fixed)) rx_time = fixed;
        else if(field == 8 && wire == 5) {
            if(!reader.fixed32(fixed)) return;
            memcpy(&snr, &fixed, 4);
            if(!std::isfinite(snr)) return;
            has_snr = true;
        }
        else if(field == 12 && wire == 0) {
            uint64_t v; if(!reader.varint(v)) return;
            rssi = float(int32_t(v)); has_rssi = true;
        }
        else if(field == 14 && wire == 0) { uint64_t v; if(!reader.varint(v)) return; via_mqtt = v != 0; }
        else if(field == 23) { uint64_t v; if(wire != 0 || !reader.varint(v) || v > 3) return; ack_proof = unsigned(v); }
        else if(!reader.skip(wire)) return;
    }
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        if(from && from != backend->state.self) {
            for(size_t i = 0; i < backend->state.node_count; ++i) {
                mesh_node_t & node = backend->state.nodes[i];
                if(node.id != from || (rx_time && rx_time < node.last_heard)) continue;
                node.rssi = rssi; node.snr = snr;
                node.has_rssi = has_rssi && !via_mqtt;
                // A radio reception with RSSI can legitimately have zero SNR,
                // which proto3 normally omits from the encoded packet.
                node.has_snr = (has_snr || has_rssi) && !via_mqtt;
                node.via_mqtt = via_mqtt;
                if(rx_time) node.last_heard = rx_time;
                ++backend->state.revision;
                break;
            }
        }
    }
    if(!decoded) return;
    uint32_t port, request_id; const uint8_t * payload; size_t payload_size;
    if(!parse_data(decoded, decoded_size, port, payload, payload_size, request_id)) return;
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(port == 5) {
        parse_routing_locked(payload, payload_size, backend, from, to, request_id, ack_proof);
        return;
    }
    if(port == 4 && payload && payload_size && from && from != kBroadcast && from != backend->state.self &&
       (to == kBroadcast || to == backend->state.self)) {
        mesh_node_t advertised{};
        if(!parse_user(payload, payload_size, advertised.name, sizeof(advertised.name),
                       advertised.short_name, sizeof(advertised.short_name), &advertised.role, &advertised)) return;
        for(size_t i = 0; i < backend->state.node_count; ++i) {
            const mesh_node_t & stored = backend->state.nodes[i];
            if(stored.id == from && !strcmp(stored.name, advertised.name) &&
               !strcmp(stored.short_name, advertised.short_name) && stored.role == advertised.role &&
               stored.has_public_key == advertised.has_public_key && stored.is_licensed == advertised.is_licensed &&
               !memcmp(stored.public_key, advertised.public_key, sizeof(stored.public_key))) return;
        }
        // Airborne User data may be rejected by the daemon's identity policy.
        // Read its authoritative DB instead of overwriting names from the packet.
        // Debounce bursts without postponing the first update indefinitely.
        if(!backend->nodes_refresh_pending) {
            backend->nodes_refresh_pending = true;
            backend->nodes_refresh_after = std::max(backend->nodes_read_after,
                std::chrono::steady_clock::now() + std::chrono::milliseconds(250));
        }
        return;
    }
    if(port == 1 && payload && payload_size && from && from != kBroadcast && from != backend->state.self) {
        if(memchr(payload, 0, payload_size)) return; // Text/UI/history strings cannot contain embedded NULs.
        // Promiscuous/forwarded direct packets are not conversations with us.
        if(to != kBroadcast && (!backend->state.self || to != backend->state.self)) {
            ++backend->state.ignored; ++backend->state.revision;
            return;
        }
        for(size_t i = 0; packet_id && i < backend->state.message_count; ++i) {
            const mesh_message_t & message = backend->state.messages[i];
            if(message.delivery == MESH_RECEIVED && message.id == packet_id &&
               message.from == from && message.to == to && message.channel == channel) return;
        }
        if(append_message(backend->state, from, rx_time ? rx_time : uint32_t(time(nullptr)),
                          reinterpret_cast<const char *>(payload), payload_size, MESH_RECEIVED,
                          packet_id, to, channel)) {
            ++backend->state.rx; ++backend->state.revision;
            history_dirty_locked(backend);
        }
    }
}

static void parse_from_radio(const uint8_t * data, size_t size, mesh_backend * backend) {
    Reader reader{data, size};
    while(reader.pos < reader.size) {
        uint32_t field; uint8_t wire; if(!reader.field(field, wire)) return;
        uint64_t value; const uint8_t * nested; size_t nested_size;
        if(field == 2 && wire == 2 && reader.bytes(nested, nested_size)) parse_packet(nested, nested_size, backend);
        else if(field == 3 && wire == 2 && reader.bytes(nested, nested_size)) {
            Reader my{nested, nested_size};
            while(my.pos < my.size) {
                uint32_t n; uint8_t w;
                if(!my.field(n, w)) break;
                if(n == 1 && w == 0 && my.varint(value)) {
                    std::lock_guard<std::mutex> guard(backend->mutex);
                    backend->state.self = uint32_t(value);
                    update_self_config_locked(backend);
                    ++backend->state.revision;
                } else if(!my.skip(w)) break;
            }
        } else if(field == 4 && wire == 2 && reader.bytes(nested, nested_size)) { std::lock_guard<std::mutex> guard(backend->mutex); parse_node(nested, nested_size, backend); ++backend->state.revision; }
        else if(field == 5 && wire == 2 && reader.bytes(nested, nested_size)) { parse_config(nested, nested_size, backend); std::lock_guard<std::mutex> guard(backend->mutex); ++backend->state.revision; }
        else if(field == 10 && wire == 2 && reader.bytes(nested, nested_size)) { parse_channel(nested, nested_size, backend); std::lock_guard<std::mutex> guard(backend->mutex); ++backend->state.revision; }
        else if(field == 11 && wire == 2 && reader.bytes(nested, nested_size)) {
            Reader queue{nested, nested_size}; uint32_t packet_id = 0; int result = 0;
            while(queue.pos < queue.size) {
                uint32_t n; uint8_t w;
                if(!queue.field(n, w)) return;
                if(n == 1 || n == 4) {
                    if(w != 0 || !queue.varint(value)) return;
                    if(n == 1) {
                        if(value > 127 && value < UINT64_MAX - 127) return;
                        result = int32_t(value); // Signed QueueStatus.res; negative errors are valid.
                    } else {
                        if(value > UINT32_MAX) return;
                        packet_id = uint32_t(value);
                    }
                } else if(!queue.skip(w)) return;
            }
            std::lock_guard<std::mutex> guard(backend->mutex);
            bool matched = false;
            bool matched_broadcast = false;
            for(size_t i = 0; i < backend->state.message_count; ++i) {
                if(backend->state.messages[i].id == packet_id &&
                   (backend->state.messages[i].delivery == MESH_QUEUED ||
                    backend->state.messages[i].delivery == MESH_UNCONFIRMED)) {
                    backend->state.messages[i].delivery = result == 0 ? MESH_SENT : MESH_FAILED;
                    // Direct messages finish their local acceptance phase here;
                    // broadcast floods keep a deadline for the implicit ACK
                    // generated when a relay rebroadcasts them.
                    matched_broadcast = backend->state.messages[i].to == kBroadcast;
                    if(result == 0 && matched_broadcast)
                        backend->message_deadlines[packet_id] = std::chrono::steady_clock::now() + std::chrono::seconds(20);
                    else
                        backend->message_deadlines.erase(packet_id);
                    matched = true;
                    break;
                }
            }
            if(result == 0) {
                if(matched) {
                    ++backend->state.tx;
                    backend->state.error = false;
                    notice(backend, matched_broadcast ?
                           "Broadcast accepted; waiting for mesh relay" :
                           "meshtasticd accepted the message; delivery unconfirmed");
                }
            } else if(matched) {
                backend->state.error = true;
                snprintf(backend->state.message, sizeof(backend->state.message), "meshtasticd rejected message (%d)", result);
            }
            if(matched) history_dirty_locked(backend);
            ++backend->state.revision;
        } else if(field == 7 && wire == 0 && reader.varint(value)) {
            std::lock_guard<std::mutex> guard(backend->mutex);
            if(backend->nodes_sync_requested && value == kOnlyNodesNonce) {
                backend->nodes_sync_requested = false;
                finish_key_read_locked(backend);
            } else if(backend->sync_requested && value == backend->config_nonce) {
                backend->config_complete_seen = true;
                complete_config_sync_locked(backend);
            }
            ++backend->state.revision;
        } else if(field == 6 && wire == 2 && reader.bytes(nested, nested_size)) {
            Reader log{nested, nested_size}; const uint8_t * message = nullptr; size_t length = 0;
            while(log.pos < log.size) { uint32_t n; uint8_t w; if(!log.field(n, w)) break; if(n == 1 && w == 2 && log.bytes(message, length)) {} else if(!log.skip(w)) break; }
            if(message) { std::lock_guard<std::mutex> guard(backend->mutex); if(backend->state.config_status != MESH_CONFIG_IDLE) continue; size_t n = std::min(length, sizeof(backend->state.message) - 1); memcpy(backend->state.message, message, n); backend->state.message[n] = 0; ++backend->state.revision; }
        } else if(!reader.skip(wire)) return;
    }
}

static void notice(mesh_backend * backend, const char * format, ...) {
    va_list args; va_start(args, format);
    vsnprintf(backend->state.message, sizeof(backend->state.message), format, args);
    va_end(args); ++backend->state.revision;
}

static bool receive_frames(socket_t socket, std::vector<uint8_t> & input, mesh_backend * backend, std::string & error) {
    uint8_t buffer[4096];
    int ready = wait_readable(socket, 100);
    if(ready == 0) return true;
    if(ready < 0) {
#ifdef _WIN32
        if(socket_error() == WSAEINTR) return true;
#else
        if(errno == EINTR) return true;
#endif
        error = socket_message("TCP receive wait failed", socket_error());
        return false;
    }
#ifdef _WIN32
    int count = recv(socket, reinterpret_cast<char *>(buffer), sizeof(buffer), 0);
#else
    ssize_t count = recv(socket, buffer, sizeof(buffer), 0);
#endif
    if(count <= 0) {
        error = count == 0 ? "meshtasticd closed the TCP connection" : socket_message("TCP receive failed", socket_error());
        return false;
    }
    input.insert(input.end(), buffer, buffer + count);
    while(input.size() >= 2) {
        /* StreamAPI is magic framed.  Do not interpret arbitrary leading
         * bytes as a length: a partial/invalid frame must be resynchronised
         * at the next 0x94 0xc3 marker. */
        if(input[0] != kFrameMagic0 || input[1] != kFrameMagic1) {
            size_t marker = 1;
            while(marker + 1 < input.size() &&
                  !(input[marker] == kFrameMagic0 && input[marker + 1] == kFrameMagic1)) {
                ++marker;
            }
            if(marker + 1 >= input.size()) {
                /* Preserve a trailing first magic byte split across recv(). */
                if(input.back() == kFrameMagic0) input.erase(input.begin(), input.end() - 1);
                else input.clear();
                return true;
            }
            input.erase(input.begin(), input.begin() + marker);
            continue;
        }
        if(input.size() < 4) return true;
        const size_t length = (size_t(input[2]) << 8) | size_t(input[3]);
        if(length > kMaxFramePayload) {
            /* Official StreamAPI drops an oversize frame and searches again
             * for the next magic marker.  Keep the search byte-aligned. */
            input.erase(input.begin(), input.begin() + 2);
            continue;
        }
        const size_t frame_size = 4 + length;
        if(input.size() < frame_size) return true;
        parse_from_radio(input.data() + 4, length, backend);
        input.erase(input.begin(), input.begin() + frame_size);
    }
    return true;
}

static void check_message_timeouts_locked(mesh_backend * backend) {
    auto now = std::chrono::steady_clock::now();
    for(auto pending = backend->message_deadlines.begin(); pending != backend->message_deadlines.end();) {
        if(now < pending->second) { ++pending; continue; }
        for(size_t i = 0; i < backend->state.message_count; ++i) {
            mesh_message_t & message = backend->state.messages[i];
            const bool waiting_for_queue = message.delivery == MESH_QUEUED;
            const bool waiting_for_broadcast_relay = message.delivery == MESH_SENT && message.to == kBroadcast;
            if(message.id == pending->first && (waiting_for_queue || waiting_for_broadcast_relay)) {
                message.delivery = MESH_UNCONFIRMED;
                history_dirty_locked(backend);
                backend->state.error = true;
                notice(backend, waiting_for_broadcast_relay ?
                       "No mesh relay heard within 20 seconds; broadcast delivery unknown" :
                       "No send response from meshtasticd within 20 seconds; delivery unknown");
                break;
            }
        }
        pending = backend->message_deadlines.erase(pending);
    }
}

static void check_apply_timeout_locked(mesh_backend * backend) {
    if(backend->apply_pending && std::chrono::steady_clock::now() >= backend->apply_deadline) {
        backend->apply_pending = false;
        backend->state.config_status = MESH_CONFIG_UNCONFIRMED;
        backend->state.error = true;
        notice(backend, "Save not confirmed within 45 seconds; check meshtasticd");
    }
}

static void run(mesh_backend * backend, mesh_config_t config) {
    std::string error;
    socket_t socket = kInvalidSocket;
    backend->connect_started = std::chrono::steady_clock::now();
    constexpr unsigned kConnectAttempts = 8;
    for(unsigned attempt = 0; attempt < kConnectAttempts && !backend->stop.load(); ++attempt) {
        socket = connect_tcp(config.host, config.port, error);
        if(socket != kInvalidSocket) break;
        {
            std::lock_guard<std::mutex> guard(backend->mutex);
            connection_detail_locked(backend, error.c_str(), true);
        }
        if(attempt + 1 < kConnectAttempts) {
            {
                std::lock_guard<std::mutex> guard(backend->mutex);
                notice(backend, "meshtasticd is not ready; retrying (%u/%u)", attempt + 1, kConnectAttempts);
            }
            unsigned delay_ms = 250u << std::min(attempt, 3u);
            for(unsigned elapsed = 0; elapsed < delay_ms && !backend->stop.load(); elapsed += 50)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    if(socket == kInvalidSocket) {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->state.busy = false;
        backend->state.error = !backend->stop.load();
        notice(backend, backend->stop.load() ? "Connection attempt cancelled" : "Unable to connect: %s", error.c_str());
        return;
    }
    uint32_t config_nonce;
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->socket = socket;
        backend->state.connect_ms = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - backend->connect_started).count());
        backend->state.active = true;
        backend->state.busy = false;
        backend->state.error = false;
        backend->state.self = 0;
        backend->state.identity_default = false;
        backend->state.node_count = 0;
        backend->nodes_sync_requested = backend->nodes_refresh_pending = false;
        backend->nodes_read_after = {};
        config_nonce = begin_config_sync_locked(backend);
        notice(backend, "Connected to meshtasticd; reading configuration");
    }
    bool transport_ok = send_frame(socket, want_config(config_nonce));
    std::string disconnect_reason;
    if(!transport_ok) disconnect_reason = "TCP write failed while requesting device settings";
    std::vector<uint8_t> input;
    while(transport_ok && !backend->stop.load()) {
        if(!receive_frames(socket, input, backend, disconnect_reason)) break;
        mesh_backend::Command command;
        bool has_command = false;
        uint32_t verify_nonce = 0;
        {
            std::lock_guard<std::mutex> guard(backend->mutex);
            check_message_timeouts_locked(backend);
            check_apply_timeout_locked(backend);
            update_peer_keys_locked(backend);
            auto now = std::chrono::steady_clock::now();
            if(backend->sync_requested && now >= backend->sync_deadline) {
                backend->state.error = true;
                disconnect_reason = "Settings sync timed out after 15s; missing:";
                if(!backend->state.self) disconnect_reason += " node ID";
                if(!backend->lora_seen) disconnect_reason += " radio";
                if(!backend->device_seen) disconnect_reason += " device";
                if(!backend->owner_seen) disconnect_reason += " owner";
                if(!backend->channel_seen) disconnect_reason += " channel";
                if(!backend->config_complete_seen) disconnect_reason += " completion";
                break;
            }
            if(backend->nodes_sync_requested && now >= backend->nodes_sync_deadline) {
                disconnect_reason = "Node list refresh timed out after 15s";
                break;
            }
            if(backend->apply_pending && backend->state.config_status == MESH_CONFIG_VERIFYING &&
               !backend->sync_requested && !backend->nodes_sync_requested && now >= backend->verify_after) {
                verify_nonce = begin_config_sync_locked(backend);
            }
            if(!backend->sync_requested && !backend->nodes_sync_requested && !backend->commands.empty()) {
                command = std::move(backend->commands.front());
                backend->commands.pop_front();
                has_command = true;
            } else if(!backend->sync_requested && !backend->nodes_sync_requested && !backend->apply_pending) {
                bool checking = false, waiting = false;
                for(const auto & exchange : backend->key_exchanges) {
                    checking |= exchange.status == MESH_KEY_CHECKING;
                    waiting |= exchange.status == MESH_KEY_WAITING;
                }
                bool key_read = (checking || waiting) && now >= backend->key_poll_after && now >= backend->nodes_read_after;
                bool private_publish = backend->private_announces_remaining && !checking &&
                                       now >= backend->private_announce_after && !local_licensed_locked(backend);
                bool publish = (backend->publish_key_pending || private_publish) && now >= backend->node_announce_after;
                if((backend->nodes_refresh_pending && now >= backend->nodes_refresh_after) || key_read || publish) {
                    command.kind = mesh_backend::Command::REFRESH;
                    command.announce_nodes = publish || (key_read && waiting);
                    has_command = true;
                }
            }
        }
        if(verify_nonce && !send_frame(socket, want_config(verify_nonce))) break;
        if(!has_command) continue;
        if(command.kind == mesh_backend::Command::APPLY) {
            uint32_t destination;
            {
                std::lock_guard<std::mutex> guard(backend->mutex);
                destination = backend->state.self;
            }
            for(const auto & admin : command.admin_requests) {
                if(backend->stop.load() || !send_frame(socket, to_radio_admin(admin, destination))) {
                    transport_ok = false;
                    break;
                }
            }
            std::lock_guard<std::mutex> guard(backend->mutex);
            if(backend->apply_pending) {
                backend->state.config_status = MESH_CONFIG_VERIFYING;
                backend->verify_after = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(command.may_reboot ? 8000 : 300);
                notice(backend, transport_ok ? "Settings sent; waiting for readback" :
                       "Connection interrupted during save; readback required");
            }
        } else if(command.kind == mesh_backend::Command::REFRESH) {
            bool announce = false;
            {
                std::lock_guard<std::mutex> guard(backend->mutex);
                const auto now = std::chrono::steady_clock::now();
                announce = command.announce_nodes && now >= backend->node_announce_after;
                if(announce) {
                    backend->node_announce_after = now + std::chrono::seconds(60);
                    backend->publish_key_pending = false;
                    // A manual refresh or missing-key retry publishes the same
                    // identity too; count it toward the private-chat budget.
                    if(backend->private_announces_remaining) {
                        --backend->private_announces_remaining;
                        backend->private_announce_after = now + std::chrono::seconds(65);
                    }
                }
                backend->key_poll_after = now + std::chrono::seconds(3);
            }
            if(announce && !send_frame(socket, node_info_ping())) {
                transport_ok = false;
                break;
            }
            if(announce) fprintf(stderr, "[meshtastic keys] Requested own NodeInfo publication via meshtasticd\n");
            {
                std::lock_guard<std::mutex> guard(backend->mutex);
                begin_nodes_sync_locked(backend);
            }
            transport_ok = send_frame(socket, want_config(kOnlyNodesNonce));
        } else {
            {
                std::lock_guard<std::mutex> guard(backend->mutex);
                if(command.destination != kBroadcast && !peer_key_ready_locked(backend, command.destination)) {
                    const bool waiting = request_peer_key_locked(backend, command.destination, true);
                    for(size_t i = 0; i < backend->state.message_count; ++i)
                        if(backend->state.messages[i].id == command.ticket) {
                            backend->state.messages[i].delivery = waiting ? MESH_WAITING_KEY : MESH_NOT_SENT;
                            ++backend->state.revision; history_dirty_locked(backend); break;
                        }
                    if(waiting) backend->key_waiting_texts.push_back(std::move(command));
                    continue;
                }
                // Start the response timer only when the text is actually dispatched.
                backend->message_deadlines[command.ticket] = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            }
            transport_ok = send_frame(socket, to_radio_packet(command.text.c_str(), command.destination, command.ticket,
                                                              command.channel, command.hop_limit));
        }
    }
    // Remove the shared descriptor before closing it so UI shutdown cannot
    // accidentally act on an OS descriptor reused by another thread.
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->socket = kInvalidSocket;
    }
    shutdown(socket,
#ifdef _WIN32
             SD_BOTH
#else
             SHUT_RDWR
#endif
    );
    close_socket(socket);
    std::lock_guard<std::mutex> guard(backend->mutex);
    backend->state.active = false;
    backend->state.busy = false;
    backend->state.config_ready = false;
    backend->sync_requested = false;
    backend->nodes_sync_requested = backend->nodes_refresh_pending = false;
    for(size_t i = 0; i < backend->state.message_count; ++i)
        if(backend->state.messages[i].delivery == MESH_QUEUED) {
            backend->state.messages[i].delivery = MESH_UNCONFIRMED;
            history_dirty_locked(backend);
        } else if(backend->state.messages[i].delivery == MESH_SENT &&
                  backend->state.messages[i].to == kBroadcast) {
            // A broadcast accepted by meshtasticd may still be waiting for
            // the mesh relay acknowledgement. Once this TCP session closes,
            // that wait cannot continue; preserve the message as unknown so
            // a later connection can still match a late ACK by packet ID.
            backend->state.messages[i].delivery = MESH_UNCONFIRMED;
            history_dirty_locked(backend);
        } else if(backend->state.messages[i].delivery == MESH_WAITING_KEY) {
            backend->state.messages[i].delivery = MESH_NOT_SENT;
            history_dirty_locked(backend);
        }
    backend->commands.clear();
    backend->key_waiting_texts.clear();
    backend->key_exchanges.clear();
    backend->publish_key_pending = false;
    backend->private_announce_started = false;
    backend->private_announces_remaining = 0;
    backend->private_announce_after = {};
    publish_key_states_locked(backend);
    backend->message_deadlines.clear();
    if(!backend->stop.load()) {
        if(disconnect_reason.empty()) disconnect_reason = "TCP write failed while sending to meshtasticd";
        connection_detail_locked(backend, disconnect_reason.c_str(), true);
    }
    if(backend->stop.load()) {
        if(backend->apply_pending) {
            backend->apply_pending = false;
            backend->state.config_status = MESH_CONFIG_UNCONFIRMED;
        }
        connection_detail_locked(backend, "Disconnected by user");
        notice(backend, "Disconnected from meshtasticd");
    } else if(backend->apply_pending) {
        backend->state.config_status = MESH_CONFIG_VERIFYING;
        notice(backend, "Waiting for meshtasticd to reconnect and verify settings");
    } else {
        backend->state.error = true;
        notice(backend, "%s", disconnect_reason.c_str());
    }
}

} // namespace

extern "C" {

void mesh_config_defaults(mesh_config_t * config) {
    if(!config) return;
    memset(config, 0, sizeof(*config));
    const char * host = getenv("MESHTASTICD_HOST"); snprintf(config->host, sizeof(config->host), "%s", host && *host ? host : "127.0.0.1");
    const char * port = getenv("MESHTASTICD_PORT"); config->port = port && *port ? unsigned(strtoul(port, nullptr, 10)) : 4403;
    config->region = 0; /* Unset until the user selects a legal region for the module. */
    config->modem_preset = 0; config->slot = 0; config->frequency_offset = 0.0f; config->override_frequency = 0.0f; config->hops = 3; config->power = 0;
    config->tx_enabled = true; config->role = 0;
    snprintf(config->name, sizeof(config->name), "Meshtastic node"); snprintf(config->short_name, sizeof(config->short_name), "MESH");
    snprintf(config->channel, sizeof(config->channel), "LongFast"); snprintf(config->key, sizeof(config->key), "AQ==");
}

bool mesh_config_validate(const mesh_config_t * config, char * error, size_t capacity) {
    const char * reason = nullptr;
    if(!config || !config->host[0]) reason = "Enter the meshtasticd host address";
    else if(!memchr(config->host, 0, sizeof(config->host)) || !memchr(config->name, 0, sizeof(config->name)) ||
            !memchr(config->short_name, 0, sizeof(config->short_name)) || !memchr(config->channel, 0, sizeof(config->channel)) ||
            !memchr(config->key, 0, sizeof(config->key))) reason = "One or more configuration fields are too long";
    else if(config->port < 1 || config->port > 65535) reason = "TCP port must be between 1 and 65535";
    else if(strlen(config->host) >= sizeof(config->host)) reason = "Host address is too long";
    else if(config->region == 0 || config->region > 37) reason = "Select a valid Meshtastic region";
    else if(config->region == 30 || config->region == 31) reason = "This meshtasticd build does not support EU_874 or EU_917";
    else if(config->slot > 255) reason = "Channel number must be between 0 and 255";
    else if(config->modem_preset > 16) reason = "Invalid modem preset";
    else if(!std::isfinite(config->frequency_offset) || config->frequency_offset < -100.0f || config->frequency_offset > 100.0f) reason = "Frequency offset must be between -100 and 100 MHz";
    else if(!std::isfinite(config->override_frequency) || config->override_frequency < 0.0f || config->override_frequency > 3000.0f) reason = "Frequency override must be between 0 and 3000 MHz";
    else if(config->role > 12) reason = "Invalid device role";
    else if(config->hops > 7) reason = "Hop limit must be between 0 and 7";
    else if(config->power < 0 || config->power > 36) reason = "TX power must be between 0 and 36 dBm";
    else if(!config->name[0] || strlen(config->name) >= sizeof(config->name)) reason = "Node name is empty or too long";
    else if(!config->short_name[0] || strlen(config->short_name) >= sizeof(config->short_name)) reason = "Short name is empty or too long";
    else if(strlen(config->channel) >= sizeof(config->channel)) reason = "Channel name is too long";
    else { std::vector<uint8_t> key; if(!base64_decode(config->key, key) || (key.size() != 0 && key.size() != 1 && key.size() != 16 && key.size() != 32)) reason = "Channel key must be valid Base64"; }
    if(error && capacity) snprintf(error, capacity, "%s", reason ? reason : "");
    return !reason;
}

mesh_backend_t * mesh_backend_create(void) {
    auto * backend = new mesh_backend;
    mesh_config_defaults(&backend->config);
    load_persistent_config(backend->config);
    // Explicit connection overrides take precedence over the cached endpoint.
    const char * host = getenv("MESHTASTICD_HOST");
    const char * port = getenv("MESHTASTICD_PORT");
    if(host && *host) snprintf(backend->config.host, sizeof(backend->config.host), "%s", host);
    if(port && *port) backend->config.port = unsigned(strtoul(port, nullptr, 10));
    select_history(backend, backend->config);
    notice(backend, "Waiting for meshtasticd at %s:%u; auto-connect enabled", backend->config.host, backend->config.port);
    return backend;
}

void mesh_backend_destroy(mesh_backend_t * backend) {
    if(!backend) return;
    backend->stop.store(true);
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        if(backend->socket != kInvalidSocket) shutdown(backend->socket,
#ifdef _WIN32
        SD_BOTH
#else
        SHUT_RDWR
#endif
        );
    }
    if(backend->worker.joinable()) backend->worker.join();
    stop_history_writer(backend);
    delete backend;
}

void mesh_backend_config(mesh_backend_t * backend, mesh_config_t * config) {
    if(!config) return;
    if(!backend) {
        mesh_config_defaults(config);
        return;
    }
    std::lock_guard<std::mutex> guard(backend->mutex);
    *config = backend->config;
}

bool mesh_backend_start(mesh_backend_t * backend, const mesh_config_t * config) {
    if(!backend || !config) return false;
    // Reading settings must work even when the radio is unset, a channel is
    // unencrypted, or the firmware reports values outside this form's range.
    if(!memchr(config->host, 0, sizeof(config->host)) || !config->host[0] ||
       config->port == 0 || config->port > 65535) {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->state.error = true;
        notice(backend, "Invalid meshtasticd host or port");
        return false;
    }
    std::thread previous;
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        if(backend->state.active || backend->state.busy) return false;
        previous = std::move(backend->worker);
    }
    if(previous.joinable()) previous.join();
    select_history(backend, *config);
    {
        std::lock_guard<std::mutex> guard(backend->mutex);
        if(backend->state.active || backend->state.busy) return false;
        backend->config = *config;
        backend->stop.store(false);
        backend->state.busy = true;
        backend->state.error = false;
        backend->state.connect_ms = backend->state.sync_ms = 0;
        connection_detail_locked(backend, "Connecting to meshtasticd");
        notice(backend, "Connecting to meshtasticd %s:%u", config->host, config->port);
    }
    try {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->worker = std::thread(run, backend, *config);
    } catch(...) {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->state.busy = false;
        backend->state.error = true;
        notice(backend, "Unable to create meshtasticd worker thread");
        return false;
    }
    return true;
}

void mesh_backend_stop(mesh_backend_t * backend) {
    if(!backend) return;
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(!backend->state.active && !backend->state.busy) return;
    backend->stop.store(true);
    backend->state.busy = true;
    if(backend->apply_pending) {
        backend->apply_pending = false;
        backend->state.config_status = MESH_CONFIG_UNCONFIRMED;
    }
    notice(backend, "Disconnecting from meshtasticd...");
    if(backend->socket != kInvalidSocket) shutdown(backend->socket,
#ifdef _WIN32
        SD_BOTH
#else
        SHUT_RDWR
#endif
    );
}

static bool send_message(mesh_backend_t * backend, const char * text, uint32_t destination, unsigned channel) {
    if(!backend || !text) return false;
    size_t size = strlen(text);
    if(!size || size > MESH_TEXT_MAX) {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->state.error = true;
        notice(backend, "Enter a message from 1 to 220 bytes");
        return false;
    }
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(!backend->state.active || !backend->state.config_ready || backend->state.busy || backend->apply_pending) {
        backend->state.error = true;
        notice(backend, "Connect to meshtasticd first");
        return false;
    }
    if(channel == MESH_CHANNELS_MAX) channel = backend->primary_channel;
    if(!destination || destination == backend->state.self || channel >= MESH_CHANNELS_MAX ||
       !backend->state.channels[channel].enabled) {
        backend->state.error = true;
        notice(backend, "Choose an enabled channel and another node");
        return false;
    }
    if(backend->commands.size() + backend->key_waiting_texts.size() >= 8) {
        backend->state.error = true;
        notice(backend, "Send queue is full");
        return false;
    }
    const bool waiting_for_key = !peer_key_ready_locked(backend, destination);
    if(waiting_for_key && !request_peer_key_locked(backend, destination, true)) {
        notice(backend, "Too many private conversations are waiting for keys. Try again shortly.");
        return false;
    }
    mesh_message_t message{};
    message.from = backend->state.self;
    message.timestamp = uint32_t(time(nullptr));
    message.delivery = MESH_QUEUED;
    if(!next_message_id_locked(backend, message.id)) {
        backend->state.error = true;
        notice(backend, "Cannot allocate a message ID. Message was not sent.");
        return false;
    }
    memcpy(message.text, text, size + 1);
    if(!append_message(backend->state, backend->state.self, message.timestamp, text, size,
                       waiting_for_key ? MESH_WAITING_KEY : MESH_QUEUED, message.id, destination, channel)) {
        backend->state.error = true;
        notice(backend, "Too many messages are still waiting for a send response");
        return false;
    }
    mesh_backend::Command command;
    command.kind = mesh_backend::Command::TEXT;
    command.text = text;
    command.ticket = message.id;
    command.destination = destination;
    command.channel = channel;
    command.hop_limit = backend->config.hops;
    if(waiting_for_key) backend->key_waiting_texts.push_back(std::move(command));
    else backend->commands.push_back(std::move(command));
    prepare_private_announcement_locked(backend, destination);
    history_dirty_locked(backend);
    notice(backend, waiting_for_key ? "Getting peer public key; message is waiting locally" :
           destination == kBroadcast ? "Message queued for all nodes" : "Private message queued");
    return true;
}

bool mesh_backend_send_on_channel(mesh_backend_t * backend, const char * text, uint32_t destination, unsigned channel) {
    if(channel >= MESH_CHANNELS_MAX) return false;
    return send_message(backend, text, destination, channel);
}

bool mesh_backend_send_to(mesh_backend_t * backend, const char * text, uint32_t destination) {
    return send_message(backend, text, destination, MESH_CHANNELS_MAX);
}

bool mesh_backend_send(mesh_backend_t * backend, const char * text) { return mesh_backend_send_to(backend, text, kBroadcast); }

void mesh_backend_prepare_peer(mesh_backend_t * backend, uint32_t peer) {
    if(!backend) return;
    std::lock_guard<std::mutex> guard(backend->mutex);
    backend->focused_peer = peer && peer != kBroadcast && peer != backend->state.self ? peer : 0;
    backend->key_exchanges.erase(std::remove_if(backend->key_exchanges.begin(), backend->key_exchanges.end(),
        [&](const auto & e) {
            if(e.peer == backend->focused_peer || (e.status != MESH_KEY_CHECKING && e.status != MESH_KEY_WAITING)) return false;
            return std::none_of(backend->key_waiting_texts.begin(), backend->key_waiting_texts.end(),
                                [&](const auto & text) { return text.destination == e.peer; });
        }), backend->key_exchanges.end());
    publish_key_states_locked(backend);
    if(backend->focused_peer && backend->state.active && backend->state.config_ready && !backend->apply_pending) {
        prepare_private_announcement_locked(backend, backend->focused_peer);
        request_peer_key_locked(backend, backend->focused_peer, true);
    }
}

void mesh_backend_mark_read(mesh_backend_t * backend, uint32_t peer, unsigned channel, uint32_t through_sequence) {
    if(!backend) return;
    std::lock_guard<std::mutex> guard(backend->mutex);
    bool changed = false;
    for(size_t i = 0; i < backend->state.message_count; ++i) {
        mesh_message_t & message = backend->state.messages[i];
        if(message.delivery != MESH_RECEIVED || message.read || message.sequence > through_sequence ||
           mesh_message_peer(&message) != peer || (peer == kBroadcast && message.channel != channel)) continue;
        message.read = true;
        changed = true;
    }
    if(changed) { history_dirty_locked(backend); ++backend->state.revision; }
}

bool mesh_backend_clear_chat(mesh_backend_t * backend, uint32_t peer, unsigned channel,
                             uint32_t through_sequence, uint32_t history_generation,
                             size_t * removed, size_t * kept_pending) {
    if(removed) *removed = 0;
    if(kept_pending) *kept_pending = 0;
    if(!backend || !peer || (peer == kBroadcast && channel >= MESH_CHANNELS_MAX)) return false;
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(history_generation != backend->state.history_generation) {
        notice(backend, "Connection changed. Reopen the chat before clearing its history.");
        return false;
    }
    if(!backend->history_worker.joinable() || backend->history_stop) {
        notice(backend, "History storage is unavailable. Chat was not cleared.");
        return false;
    }
    size_t kept = 0, deleted = 0, pending = 0;
    const size_t old_count = backend->state.message_count;
    for(size_t i = 0; i < old_count; ++i) {
        const mesh_message_t & message = backend->state.messages[i];
        bool selected = message.sequence <= through_sequence && mesh_message_peer(&message) == peer &&
                        (peer != kBroadcast || message.channel == channel);
        if(selected) {
            // Keep records referenced by the sending worker. Never cancel a send
            // or discard its receipt tracking as a side effect of clearing history.
            bool in_flight = message.delivery == MESH_QUEUED || message.delivery == MESH_WAITING_KEY ||
                (message.delivery != MESH_RECEIVED && backend->message_deadlines.count(message.id));
            if(!in_flight) { ++deleted; continue; }
            ++pending;
        }
        if(kept != i) backend->state.messages[kept] = message;
        ++kept;
    }
    if(deleted) {
        memset(backend->state.messages + kept, 0, (old_count - kept) * sizeof(mesh_message_t));
        backend->state.message_count = kept;
        // Preserve the sequence high-water mark so new arrivals still become unread.
        history_dirty_locked(backend);
    }
    if(removed) *removed = deleted;
    if(kept_pending) *kept_pending = pending;
    notice(backend, "Cleared %u local messages; kept %u pending messages", unsigned(deleted), unsigned(pending));
    return true;
}

bool mesh_backend_announce(mesh_backend_t * backend) {
    if(!backend) return false;
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(!backend->state.active || backend->state.busy || backend->apply_pending || backend->sync_requested || backend->nodes_sync_requested || backend->socket == kInvalidSocket || backend->commands.size() >= 8) return false;
    for(const auto & pending : backend->commands)
        if(pending.kind == mesh_backend::Command::REFRESH) return false;
    mesh_backend::Command command;
    command.kind = mesh_backend::Command::REFRESH;
    const auto now = std::chrono::steady_clock::now();
    command.announce_nodes = now >= backend->node_announce_after;
    notice(backend, command.announce_nodes ?
           "Node info exchange requested; refresh Nodes on the other device too" :
           "Refreshing list; node info broadcasts are limited to once per minute");
    backend->commands.push_back(std::move(command));
    return true;
}

bool mesh_backend_apply_config(mesh_backend_t * backend, const mesh_config_t * config) {
    if(!backend || !config) return false;
    char error[160];
    if(!mesh_config_validate(config, error, sizeof(error))) {
        std::lock_guard<std::mutex> guard(backend->mutex);
        backend->state.error = true;
        notice(backend, "%s", error);
        return false;
    }
    std::lock_guard<std::mutex> guard(backend->mutex);
    if(!backend->state.active || backend->state.busy || backend->socket == kInvalidSocket || backend->commands.size() >= 6) {
        backend->state.error = true;
        notice(backend, "Connect to meshtasticd before saving configuration");
        return false;
    }
    if(!backend->state.config_ready || !backend->state.self || backend->state.self == kBroadcast) {
        backend->state.error = true;
        notice(backend, "Waiting for meshtasticd to sync local configuration");
        return false;
    }
    if(backend->apply_pending) return false;
    if(same_saved_config(backend->config, *config)) {
        backend->state.config_status = MESH_CONFIG_VERIFIED;
        snprintf(backend->state.config_detail, sizeof(backend->state.config_detail), "Configuration already matches the device");
        backend->state.error = false;
        notice(backend, "Configuration already matches the device");
        return true;
    }
    mesh_backend::Command command;
    command.kind = mesh_backend::Command::APPLY;
    // LoRa comes last because initial region provisioning can change NodeNum.
    if(config->role != backend->config.role) {
        command.admin_requests.push_back(admin_set_device_config(backend, *config));
        command.may_reboot = true;
    }
    if(strcmp(config->channel, backend->config.channel) || strcmp(config->key, backend->config.key))
        command.admin_requests.push_back(admin_set_channel(backend, *config));
    if(strcmp(config->name, backend->config.name) || strcmp(config->short_name, backend->config.short_name)) {
        command.admin_requests.push_back(admin_set_owner(backend, *config));
        command.may_reboot = true;
    }
    if(!same_lora_config(backend->config, *config)) {
        command.admin_requests.push_back(admin_set_lora_config(backend, *config));
        command.may_reboot = true;
    }
    for(const auto & admin : command.admin_requests) {
        if(to_radio_admin(admin, backend->state.self).size() > kMaxFramePayload) {
            backend->state.error = true;
            notice(backend, "Configuration exceeds the protocol packet limit");
            return false;
        }
    }
    backend->apply_target = *config;
    backend->apply_before = backend->config;
    backend->apply_pending = true;
    backend->apply_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    backend->state.config_status = MESH_CONFIG_SAVING;
    backend->state.config_detail[0] = 0;
    backend->state.error = false;
    backend->state.config_ready = false;
    backend->sync_requested = false;
    backend->commands.push_back(std::move(command));
    notice(backend, "Submitting changed settings to meshtasticd");
    return true;
}

void mesh_backend_snapshot(mesh_backend_t * backend, mesh_snapshot_t * snapshot) {
    if(!snapshot) return;
    if(!backend) {
        memset(snapshot, 0, sizeof(*snapshot));
        snapshot->error = true;
        snprintf(snapshot->message, sizeof(snapshot->message), "Backend unavailable");
        return;
    }
    std::lock_guard<std::mutex> guard(backend->mutex);
    check_message_timeouts_locked(backend);
    check_apply_timeout_locked(backend);
    *snapshot = backend->state;
    snapshot->history_revision = backend->history_revision;
    snapshot->history_saved_revision = backend->history_saved_revision;
}

} // extern "C"
