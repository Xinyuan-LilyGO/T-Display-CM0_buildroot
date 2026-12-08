#include "../src/map_downloader.cpp"
#include <cassert>

int main(int argc, char ** argv) {
    assert(argc == 3);
    assert(valid_png(fs::path(argv[1]))); // Real 256 x 256 PNG.
    std::vector<Tile> world;
    assert(plan_tiles(2,5,-180,-85.05112878,180,85.05112878,world));
    assert(world.size()==1360 && world.front().zoom==2 && world.back().zoom==5);
    bool seen[4][32][32] = {};
    unsigned counts[4] = {}, last_zoom = 2;
    for(const Tile & t : world) {
        assert(t.zoom>=last_zoom && t.zoom<=5 && t.x>=0 && t.y>=0 && t.x<(1<<t.zoom) && t.y<(1<<t.zoom));
        assert(!seen[t.zoom-2][t.x][t.y]); seen[t.zoom-2][t.x][t.y]=true;
        ++counts[t.zoom-2]; last_zoom=t.zoom;
    }
    assert(counts[0]==16 && counts[1]==64 && counts[2]==256 && counts[3]==1024);
    fs::path temporary = fs::path(argv[2]) / "truncated-tile.png";
    {
        std::ifstream original(argv[1], std::ios::binary);
        char prefix[32]; original.read(prefix, sizeof(prefix));
        std::ofstream truncated(temporary, std::ios::binary);
        truncated.write(prefix, sizeof(prefix));
    }
    assert(!valid_png(temporary));
    fs::remove(temporary);
    mesh_map_downloader_t * downloader = mesh_map_downloader_create();
    // Bound allocation before spawning workers, even for a nearly global range.
    assert(!mesh_map_downloader_start(downloader, argv[2], "https://example.invalid", 10, 18,
                                     -179, -85, 179, 85));
    mesh_map_download_snapshot_t snapshot;
    mesh_map_downloader_snapshot(downloader, &snapshot);
    assert(snapshot.error && !snapshot.active && snapshot.total == 0);
    assert(strstr(snapshot.message, "too large"));
    fs::path cache = fs::path(argv[2]) / "map-cache-regression";
    fs::path tile = cache / "12" / "3346" / "1783.png";
    fs::create_directories(tile.parent_path());
    fs::copy_file(argv[1], tile, fs::copy_options::overwrite_existing);
    mesh_map_view_t stored{22.65,114.175,15,2}, loaded{};
    assert(mesh_map_view_save(cache.string().c_str(), &stored));
    assert(mesh_map_view_load(cache.string().c_str(), &loaded));
    assert(loaded.latitude==stored.latitude && loaded.longitude==stored.longitude && loaded.zoom==15 && loaded.scope==2);
    stored.zoom=13; assert(mesh_map_view_save(cache.string().c_str(), &stored));
    assert(mesh_map_view_load(cache.string().c_str(), &loaded) && loaded.zoom==13);
    stored={0,0,2,3}; assert(mesh_map_view_save(cache.string().c_str(), &stored));
    assert(mesh_map_view_load(cache.string().c_str(), &loaded) && loaded.zoom==2 && loaded.scope==3);
    stored.scope=4; assert(!mesh_map_view_save(cache.string().c_str(), &stored));
    { std::ofstream bad(cache / "view.conf"); bad << "1 22.65 114.175"; }
    assert(!mesh_map_view_load(cache.string().c_str(), &loaded));
    assert(mesh_map_view_discover(cache.string().c_str(), &loaded));
    assert(loaded.zoom==12 && tile_x(loaded.longitude,12)==3346 && tile_y(loaded.latitude,12)==1783);
    std::atomic<bool> cancelled{false}; uint64_t bytes=0;
    assert(download_tile({12,3346,1783},cache,"https://example.invalid",false,cancelled,&bytes));
    assert(bytes==0); // Cache hit returns before any downloader or network request.
    mesh_map_downloader_cancel(downloader);
    mesh_map_downloader_destroy(downloader);
    assert(valid_png(tile)); // Stopping/destruction never removes completed tiles.
    fs::remove(cache / "view.conf"); fs::remove(tile);
    fs::remove(tile.parent_path()); fs::remove(cache / "12"); fs::remove(cache);
    puts("Global coverage/count/order, tile cache reuse, stop retention, saved view, legacy discovery and bounded planning passed");
}
