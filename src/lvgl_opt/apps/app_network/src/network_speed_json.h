#ifndef NETWORK_SPEED_JSON_H
#define NETWORK_SPEED_JSON_H
#include <cstdlib>
#include "lv_conf_expanded.h"
#include <rapidjson/document.h>
#include <cmath>
#include <cstdio>
/* Do not change RapidJSON's shared allocator definitions used by ThorVG. */
class NetworkJsonAllocator {
public:
    static const bool kNeedFree = true;
    void *Malloc(size_t size) { return std::malloc(size); }
    void *Realloc(void *ptr, size_t, size_t size) { return std::realloc(ptr, size); }
    static void Free(void *ptr) { std::free(ptr); }
};
/* Only the final receiver aggregate is a completed throughput measurement. */
static bool parse_rate(const char *json, double *mbps, char *error, size_t size)
{
    rapidjson::GenericDocument<rapidjson::UTF8<>,
        rapidjson::MemoryPoolAllocator<NetworkJsonAllocator>, NetworkJsonAllocator> doc;
    doc.Parse(json);
    if(doc.HasParseError() || !doc.IsObject()) {
        snprintf(error, size, "Invalid iperf3 output; check version and --bind-dev support"); return false;
    }
    if(doc.HasMember("error") && doc["error"].IsString()) {
        snprintf(error, size, "iperf3: %s", doc["error"].GetString()); return false;
    }
    if(doc.HasMember("end") && doc["end"].IsObject()) {
        const auto &end = doc["end"];
        if(end.HasMember("sum_received") && end["sum_received"].IsObject()) {
            const auto &sum = end["sum_received"];
            if(sum.HasMember("bits_per_second") && sum["bits_per_second"].IsNumber() &&
               sum.HasMember("seconds") && sum["seconds"].IsNumber() && sum["seconds"].GetDouble() > 0) {
                double rate = sum["bits_per_second"].GetDouble();
                if(std::isfinite(rate) && rate >= 0) { *mbps = rate / 1000000.; return true; }
            }
        }
    }
    snprintf(error, size, "iperf3 returned no final receiver throughput");
    return false;
}

#endif
