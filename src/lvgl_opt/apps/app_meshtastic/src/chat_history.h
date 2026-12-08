#ifndef MESHTASTIC_CHAT_HISTORY_H
#define MESHTASTIC_CHAT_HISTORY_H

#include "mesh_backend.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <atomic>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

// Local storage only. This format is unrelated to Meshtastic's wire protocol.
namespace mesh_history {
enum class Load { missing, loaded, invalid, error };
inline void put32(std::vector<uint8_t> & out, uint32_t value) {
    for(unsigned i = 0; i < 4; ++i) out.push_back(uint8_t(value >> (i * 8)));
}
inline uint32_t get32(const std::vector<uint8_t> & in, size_t & pos) {
    uint32_t value = 0;
    for(unsigned i = 0; i < 4; ++i) value |= uint32_t(in[pos++]) << (i * 8);
    return value;
}
inline uint32_t checksum(const uint8_t * data, size_t size) {
    uint32_t crc = 0xffffffffu;
    for(size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for(unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
inline std::string path_for(const char * config_path, const mesh_config_t & config) {
    const char * hex = "0123456789abcdef";
    std::string name;
    for(const unsigned char * c = reinterpret_cast<const unsigned char *>(config.host); *c; ++c) {
        name += hex[*c >> 4]; name += hex[*c & 15];
    }
    return (std::filesystem::path(std::string(config_path) + ".history") /
            (name + "-" + std::to_string(config.port) + ".bin")).string();
}
inline Load load(const std::string & path, std::vector<mesh_message_t> & messages) {
    FILE * file = fopen(path.c_str(), "rb");
    if(!file) return errno == ENOENT ? Load::missing : Load::error;
    // Hard limit before allocation, including corrupt/untrusted files.
    const size_t limit = 16 + MESH_MESSAGES_MAX * (40 + MESH_RX_TEXT_MAX);
    std::vector<uint8_t> bytes(limit + 1);
    size_t size = fread(bytes.data(), 1, bytes.size(), file);
    bool failed = ferror(file) != 0;
    fclose(file);
    if(failed) return Load::error;
    if(size < 16 || size > limit || memcmp(bytes.data(), "MCHAT01\n", 8)) return Load::invalid;
    bytes.resize(size);
    size_t crc_pos = size - 4;
    if(checksum(bytes.data(), size - 4) != get32(bytes, crc_pos)) return Load::invalid;
    size_t pos = 8;
    uint32_t count = get32(bytes, pos);
    if(count > MESH_MESSAGES_MAX) return Load::invalid;
    std::vector<mesh_message_t> restored;
    for(uint32_t i = 0; i < count; ++i) {
        if(pos + 40 > size - 4) return Load::invalid;
        mesh_message_t m{};
        m.id = get32(bytes, pos); m.from = get32(bytes, pos); m.to = get32(bytes, pos);
        m.timestamp = get32(bytes, pos); m.sequence = get32(bytes, pos); m.channel = get32(bytes, pos);
        uint32_t delivery = get32(bytes, pos);
        m.routing_error = get32(bytes, pos);
        uint32_t read = get32(bytes, pos), length = get32(bytes, pos);
        if(!m.id || !m.from || m.from == MESH_BROADCAST_NODE || !m.to || !m.sequence ||
           (i && m.sequence <= restored.back().sequence) || m.channel >= MESH_CHANNELS_MAX ||
           delivery > MESH_NOT_SENT || read > 1 || !length || length > MESH_RX_TEXT_MAX ||
           pos + length > size - 4 || memchr(bytes.data() + pos, 0, length)) return Load::invalid;
        m.delivery = mesh_delivery_t(delivery);
        // A previous process cannot still have a live send operation. Never resend automatically.
        if(m.delivery == MESH_QUEUED) m.delivery = MESH_UNCONFIRMED;
        if(m.delivery == MESH_WAITING_KEY) m.delivery = MESH_NOT_SENT;
        m.read = read != 0;
        memcpy(m.text, bytes.data() + pos, length); pos += length;
        restored.push_back(m);
    }
    if(pos != size - 4) return Load::invalid;
    messages.swap(restored);
    return Load::loaded;
}
inline bool save(const std::string & path, const std::vector<mesh_message_t> & messages) {
    std::vector<uint8_t> bytes{'M','C','H','A','T','0','1','\n'};
    put32(bytes, uint32_t(messages.size()));
    for(const auto & m : messages) {
        put32(bytes, m.id); put32(bytes, m.from); put32(bytes, m.to); put32(bytes, m.timestamp);
        put32(bytes, m.sequence); put32(bytes, m.channel); put32(bytes, uint32_t(m.delivery));
        put32(bytes, m.routing_error); put32(bytes, m.read ? 1 : 0);
        size_t length = strlen(m.text); put32(bytes, uint32_t(length));
        bytes.insert(bytes.end(), m.text, m.text + length);
    }
    put32(bytes, checksum(bytes.data(), bytes.size()));
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    if(error) return false;
    static std::atomic<unsigned> counter{0};
#ifdef _WIN32
    int pid = _getpid();
#else
    int pid = int(getpid());
#endif
    std::string temporary = path + "." + std::to_string(pid) + "." + std::to_string(++counter) + ".tmp";
#ifdef _WIN32
    int fd = _open(temporary.c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if(fd < 0) return false;
    FILE * file = _fdopen(fd, "wb");
    if(!file) { _close(fd); remove(temporary.c_str()); return false; }
#else
    int fd = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if(fd < 0) return false;
    FILE * file = fdopen(fd, "wb");
    if(!file) { close(fd); remove(temporary.c_str()); return false; }
#endif
    bool written = fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    if(fflush(file) != 0) written = false;
#ifdef _WIN32
    if(_commit(fd) != 0) written = false;
#else
    if(fsync(fd) != 0) written = false;
#endif
    if(fclose(file) != 0) written = false;
    if(!written) { remove(temporary.c_str()); return false; }
#ifdef _WIN32
    bool replaced = MoveFileExA(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    bool replaced = rename(temporary.c_str(), path.c_str()) == 0;
    if(replaced) {
        int directory = open(std::filesystem::path(path).parent_path().c_str(), O_RDONLY | O_DIRECTORY);
        if(directory < 0) replaced = false;
        else { if(fsync(directory) != 0) replaced = false; close(directory); }
    }
#endif
    if(!replaced) remove(temporary.c_str());
    return replaced;
}
} // namespace mesh_history
#endif
