#include "map_downloader.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <iomanip>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Tile {
    unsigned zoom;
    int x;
    int y;
};

struct DownloaderState {
    std::mutex mutex;
    std::thread worker;
    std::atomic<bool> cancel{false};
    bool active = false;
    bool cancelling = false;
    bool error = false;
    unsigned total = 0;
    std::atomic<unsigned> completed{0};
    std::atomic<unsigned> downloaded{0};
    std::atomic<unsigned> cached{0};
    std::atomic<unsigned> failed{0};
    std::atomic<uint64_t> bytes{0};
    std::chrono::steady_clock::time_point started{};
    std::string message = "Wi-Fi map download is ready";
};

static double clamp_lat(double latitude) {
    return std::max(-85.05112878, std::min(85.05112878, latitude));
}

static int tile_x(double longitude, unsigned zoom) {
    const int world = 1 << zoom;
    const double value = (longitude + 180.0) / 360.0 * world;
    return std::max(0, std::min(world - 1, static_cast<int>(value)));
}

static int tile_y(double latitude, unsigned zoom) {
    const int world = 1 << zoom;
    const double radians = clamp_lat(latitude) * 3.14159265358979323846 / 180.0;
    const double value = (1.0 - std::asinh(std::tan(radians)) / 3.14159265358979323846) / 2.0 * world;
    return std::max(0, std::min(world - 1, static_cast<int>(value)));
}

static bool plan_tiles(unsigned min_zoom, unsigned max_zoom, double west, double south,
                       double east, double north, std::vector<Tile> & tiles) {
    tiles.clear();
    for(unsigned zoom = min_zoom; zoom <= max_zoom; ++zoom) {
        const int world = 1 << zoom;
        const int west_x = tile_x(west, zoom);
        const int east_x = tile_x(east, zoom);
        const int north_y = tile_y(north, zoom);
        const int south_y = tile_y(south, zoom);
        uint64_t level_count = uint64_t(east_x - west_x + 1) * uint64_t(south_y - north_y + 1);
        if(tiles.size() + level_count > 50000) return false;
        for(int x = west_x; x <= east_x; ++x)
            for(int y = north_y; y <= south_y; ++y)
                if(y >= 0 && y < world) tiles.push_back({zoom, x, y});
    }
    if(tiles.empty()) return false;
    // Load the center of each zoom first, so useful tiles appear early.
    const double center_lon = (west + east) * 0.5, center_lat = (south + north) * 0.5;
    std::stable_sort(tiles.begin(), tiles.end(), [&](const Tile & a, const Tile & b) {
        if(a.zoom != b.zoom) return a.zoom < b.zoom;
        int cx = tile_x(center_lon, a.zoom), cy = tile_y(center_lat, a.zoom);
        int64_t ax = a.x - cx, ay = a.y - cy, bx = b.x - cx, by = b.y - cy;
        return ax * ax + ay * ay < bx * bx + by * by;
    });
    return true;
}

static std::string shell_quote(const std::string & value) {
    std::string result("'");
    for(char c : value) {
        if(c == '\'') result += "'\\''";
        else result += c;
    }
    result += '\'';
    return result;
}

static bool command_available(const char * name) {
#ifdef _WIN32
    char command[128];
    std::snprintf(command, sizeof(command), "where %s >NUL 2>NUL", name);
#else
    char command[128];
    std::snprintf(command, sizeof(command), "command -v %s >/dev/null 2>&1", name);
#endif
    return std::system(command) == 0;
}

static bool valid_png(const fs::path & path) {
    std::ifstream file(path, std::ios::binary);
    unsigned char header[24] = {}, end[12] = {};
    if(!file.read(reinterpret_cast<char *>(header), sizeof(header))) return false;
    static const unsigned char expected_header[24] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R',
        0, 0, 1, 0, 0, 0, 1, 0 // 256 x 256, including small solid-color tiles.
    };
    static const unsigned char expected_end[12] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
    if(std::memcmp(header, expected_header, sizeof(header)) != 0) return false;
    file.seekg(0, std::ios::end);
    if(file.tellg() < 57) return false;
    file.seekg(-12, std::ios::end);
    return file.read(reinterpret_cast<char *>(end), sizeof(end)) &&
           std::memcmp(end, expected_end, sizeof(end)) == 0;
}

static bool download_tile(const Tile & tile,
                          const fs::path & root,
                          const std::string & server,
                          bool use_curl,
                          const std::atomic<bool> & cancel,
                          uint64_t * bytes) {
    if(cancel.load()) return false;
    fs::path target = root / std::to_string(tile.zoom) / std::to_string(tile.x) /
                      (std::to_string(tile.y) + ".png");
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    if(error) return false;
    if(fs::is_regular_file(target, error) && !error && valid_png(target)) {
        return true;
    }
    fs::path temporary = target;
    temporary += ".part";
    fs::remove(temporary, error);
    std::string url = server;
    if(!url.empty() && url.back() == '/') url.pop_back();
    url += "/" + std::to_string(tile.zoom) + "/" + std::to_string(tile.x) + "/" + std::to_string(tile.y) + ".png";
    const std::string quoted_temp = shell_quote(temporary.string());
    const std::string quoted_url = shell_quote(url);
    std::string command;
    if(use_curl) {
        command = "curl --location --fail --silent --show-error --connect-timeout 10 --max-time 45 "
                  "--retry 2 --retry-delay 1 -A 'Meshtastic-LVGL-offline-map/1.0' -o " + quoted_temp + " " + quoted_url;
    } else {
        /* Use BusyBox-compatible short options; some firmware images do not
         * implement GNU wget's --tries/--user-agent long options. */
        command = "wget -q -T 45 -t 3 -U 'Meshtastic-LVGL-offline-map/1.0' -O " + quoted_temp + " " + quoted_url;
    }
    if(std::system(command.c_str()) != 0 || cancel.load() || !valid_png(temporary)) {
        fs::remove(temporary, error);
        return false;
    }
    uint64_t size = fs::file_size(temporary, error);
    if(error) size = 0;
    fs::rename(temporary, target, error);
    if(error) {
        fs::remove(target, error);
        fs::rename(temporary, target, error);
    }
    if(error) {
        fs::remove(temporary, error);
        return false;
    }
    if(bytes) *bytes = size;
    return true;
}

static void run_download(DownloaderState * state,
                         std::vector<Tile> tiles,
                         fs::path root,
                         std::string server) {
    const bool use_curl = command_available("curl");
    const bool use_wget = !use_curl && command_available("wget");
    if(!use_curl && !use_wget) {
        std::lock_guard<std::mutex> guard(state->mutex);
        state->error = true;
        state->active = false;
        state->message = "Wi-Fi map download needs curl or wget on the device";
        return;
    }
    // HTTPS may be handled by wget itself (GNU or BusyBox internal TLS).
    // Let the installed downloader negotiate TLS instead of requiring an
    // openssl executable that many valid firmware builds do not need.
    std::error_code error;
    fs::create_directories(root, error);
    if(error) {
        std::lock_guard<std::mutex> guard(state->mutex);
        state->error = true;
        state->active = false;
        state->message = "Cannot create the map download folder";
        return;
    }

    /* BusyBox starts a separate process for each wget and, for HTTPS, often
     * another openssl process. Keep that path light on the target board. */
    const unsigned max_workers = use_curl ? 4u : 2u;
    const unsigned worker_count = std::min<unsigned>(max_workers, std::max<unsigned>(1, static_cast<unsigned>(tiles.size())));
    {
        std::lock_guard<std::mutex> guard(state->mutex);
        state->message = "Downloading map tiles...";
    }
    std::atomic<size_t> next{0};
    std::vector<std::thread> workers;
    workers.reserve(worker_count);
    for(unsigned worker = 0; worker < worker_count; ++worker) {
        workers.emplace_back([&]() {
            for(;;) {
                if(state->cancel.load()) return;
                const size_t index = next.fetch_add(1);
                if(index >= tiles.size()) return;
                const Tile & tile = tiles[index];
                fs::path target = root / std::to_string(tile.zoom) / std::to_string(tile.x) /
                                  (std::to_string(tile.y) + ".png");
                std::error_code file_error;
                bool cached = fs::is_regular_file(target, file_error) && !file_error && valid_png(target);
                if(cached) {
                    state->cached.fetch_add(1);
                    state->completed.fetch_add(1);
                    continue;
                }
                uint64_t bytes = 0;
                if(download_tile(tile, root, server, use_curl, state->cancel, &bytes)) {
                    state->downloaded.fetch_add(1);
                    state->bytes.fetch_add(bytes);
                } else if(!state->cancel.load()) {
                    state->failed.fetch_add(1);
                }
                state->completed.fetch_add(1);
            }
        });
    }
    for(std::thread & worker : workers) worker.join();
    const bool cancelled = state->cancel.load();
    const unsigned failed = state->failed.load();
    {
        std::lock_guard<std::mutex> guard(state->mutex);
        state->active = false;
        state->cancelling = false;
        state->error = failed != 0 && !cancelled;
        if(cancelled) state->message = "Map download cancelled";
        else if(failed) {
            char message[192];
            std::snprintf(message, sizeof(message), "Map download finished with %u failed tiles", failed);
            state->message = message;
        } else {
            char message[192];
            std::snprintf(message, sizeof(message), "Map download complete: %u new tiles, %u cached", state->downloaded.load(), state->cached.load());
            state->message = message;
        }
    }
}

} // namespace

struct mesh_map_downloader {
    DownloaderState state;
};

static bool valid_view(const mesh_map_view_t & view) {
    return std::isfinite(view.latitude) && std::isfinite(view.longitude) &&
           view.latitude >= -85.05112878 && view.latitude <= 85.05112878 &&
           view.longitude >= -180 && view.longitude <= 180 &&
           view.zoom >= 2 && view.zoom <= 18 && view.scope <= 3;
}

extern "C" bool mesh_map_view_load(const char * root, mesh_map_view_t * view) {
    if(!root || !*root || !view) return false;
    std::ifstream file(fs::path(root) / "view.conf");
    mesh_map_view_t value{}; unsigned version = 0;
    if(!(file >> version >> value.latitude >> value.longitude >> value.zoom >> value.scope) ||
       version != 1 || !valid_view(value)) return false;
    file >> std::ws;
    if(!file.eof()) return false;
    *view = value;
    return true;
}

extern "C" bool mesh_map_view_save(const char * root, const mesh_map_view_t * view) {
    if(!root || !*root || !view || !valid_view(*view)) return false;
    std::error_code error;
    fs::create_directories(root, error);
    if(error) return false;
    fs::path target = fs::path(root) / "view.conf", temporary = target;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::trunc);
    file << "1 " << std::setprecision(12) << view->latitude << ' ' << view->longitude << ' '
         << view->zoom << ' ' << view->scope << '\n';
    file.close();
    if(!file) { fs::remove(temporary, error); return false; }
    fs::rename(temporary, target, error);
#ifdef _WIN32
    if(error) { fs::remove(target, error); fs::rename(temporary, target, error); }
#endif
    if(error) { fs::remove(temporary, error); return false; }
    return true;
}

extern "C" bool mesh_map_view_discover(const char * root, mesh_map_view_t * view) {
    if(!root || !*root || !view) return false;
    // Older app versions saved tiles without a view. Find a real tile to display.
    const unsigned zooms[] = {12, 11, 10, 13, 14, 15, 9, 8, 7, 6, 5, 4, 3, 2, 16, 17, 18};
    for(unsigned zoom : zooms) {
        std::error_code error;
        fs::directory_iterator columns(fs::path(root) / std::to_string(zoom), error), end;
        for(; !error && columns != end; columns.increment(error)) {
            std::string x_text = columns->path().filename().string();
            if(x_text.empty() || x_text.size() > 6 || x_text.find_first_not_of("0123456789") != std::string::npos) continue;
            unsigned x = unsigned(std::strtoul(x_text.c_str(), nullptr, 10));
            if(x >= (1u << zoom)) continue;
            std::error_code row_error;
            fs::directory_iterator rows(columns->path(), row_error);
            for(; !row_error && rows != end; rows.increment(row_error)) {
                if(rows->path().extension() != ".png") continue;
                std::string y_text = rows->path().stem().string();
                if(y_text.empty() || y_text.size() > 6 || y_text.find_first_not_of("0123456789") != std::string::npos) continue;
                unsigned y = unsigned(std::strtoul(y_text.c_str(), nullptr, 10));
                if(y >= (1u << zoom) || !valid_png(rows->path())) continue;
                double world = double(1u << zoom);
                view->longitude = (x + 0.5) / world * 360.0 - 180.0;
                view->latitude = std::atan(std::sinh(3.14159265358979323846 * (1.0 - 2.0 * (y + 0.5) / world))) * 180.0 / 3.14159265358979323846;
                view->zoom = zoom; view->scope = 0;
                return true;
            }
        }
    }
    return false;
}

extern "C" mesh_map_downloader_t * mesh_map_downloader_create(void) {
    return new mesh_map_downloader();
}

extern "C" void mesh_map_downloader_destroy(mesh_map_downloader_t * downloader) {
    if(!downloader) return;
    DownloaderState & state = downloader->state;
    state.cancel = true;
    if(state.worker.joinable()) state.worker.join();
    delete downloader;
}

extern "C" bool mesh_map_downloader_start(mesh_map_downloader_t * downloader,
                                            const char * root,
                                            const char * tile_server,
                                            unsigned min_zoom,
                                            unsigned max_zoom,
                                            double west,
                                            double south,
                                            double east,
                                            double north) {
    if(!downloader || !root || !*root || !tile_server || !*tile_server || min_zoom > max_zoom || max_zoom > 18 ||
       !std::isfinite(west) || !std::isfinite(east) || !std::isfinite(south) || !std::isfinite(north) ||
       west < -180 || east > 180 || south < -85.05112878 || north > 85.05112878 ||
       west >= east || south >= north) return false;
    DownloaderState & state = downloader->state;
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        if(state.active) return false;
    }
    if(state.worker.joinable()) state.worker.join();
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.cancel = false;
        state.cancelling = false;
        state.error = false;
        state.completed = 0;
        state.downloaded = 0;
        state.cached = 0;
        state.failed = 0;
        state.bytes = 0;
        state.started = std::chrono::steady_clock::now();
        state.message = "Preparing Wi-Fi map download...";
    }
    std::vector<Tile> tiles;
    if(!plan_tiles(min_zoom, max_zoom, west, south, east, north, tiles)) {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.total = 0;
        state.error = true;
        state.message = "Area is too large; select a smaller download range";
        return false;
    }
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.total = static_cast<unsigned>(tiles.size());
        state.active = true;
    }
    try {
        state.worker = std::thread(run_download, &state, std::move(tiles), fs::path(root), std::string(tile_server));
    } catch(...) {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.active = false;
        state.error = true;
        state.message = "Unable to start the map download";
        return false;
    }
    return true;
}

extern "C" void mesh_map_downloader_cancel(mesh_map_downloader_t * downloader) {
    if(!downloader) return;
    DownloaderState & state = downloader->state;
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        if(state.active) {
            state.cancelling = true;
            state.message = "Stopping map download...";
        }
    }
    if(!state.worker.joinable()) return;
    state.cancel = true;
}

extern "C" void mesh_map_downloader_snapshot(mesh_map_downloader_t * downloader,
                                               mesh_map_download_snapshot_t * snapshot) {
    if(!snapshot) return;
    std::memset(snapshot, 0, sizeof(*snapshot));
    if(!downloader) return;
    DownloaderState & state = downloader->state;
    std::lock_guard<std::mutex> guard(state.mutex);
    snapshot->active = state.active;
    snapshot->cancelling = state.cancelling;
    snapshot->error = state.error;
    snapshot->total = state.total;
    snapshot->completed = state.completed.load();
    snapshot->downloaded = state.downloaded.load();
    snapshot->cached = state.cached.load();
    snapshot->failed = state.failed.load();
    snapshot->bytes = state.bytes.load();
    if(state.active) {
        double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.started).count();
        snapshot->elapsed_seconds = static_cast<unsigned>(elapsed);
        if(elapsed > 0) snapshot->bytes_per_second = snapshot->bytes / elapsed;
        unsigned attempts = snapshot->downloaded + snapshot->failed;
        if(elapsed >= 3 && attempts >= 2 && snapshot->completed < snapshot->total)
            snapshot->remaining_seconds = static_cast<unsigned>(std::ceil(
                (snapshot->total - snapshot->completed) * elapsed / attempts));
    }
    std::snprintf(snapshot->message, sizeof(snapshot->message), "%s", state.message.c_str());
}
