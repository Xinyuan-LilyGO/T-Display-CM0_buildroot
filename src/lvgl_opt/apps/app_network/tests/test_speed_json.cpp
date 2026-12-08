#include "../src/network_speed_json.h"
#include <cassert>
#include <cstring>

int main()
{
    double mbps = -1;
    char error[192];
    assert(parse_rate(R"({"intervals":[{"sum":{"bits_per_second":1}}],"end":{"sum_sent":{"bits_per_second":96000000},"sum_received":{"seconds":10.02,"bits_per_second":94300000}}})", &mbps, error, sizeof(error)));
    assert(std::fabs(mbps - 94.3) < 0.000001);
    assert(parse_rate(R"({"end":{"sum_received":{"seconds":10,"bits_per_second":0}}})", &mbps, error, sizeof(error)) && mbps == 0);
    assert(!parse_rate(R"({"error":"unable to connect to server: Connection refused"})", &mbps, error, sizeof(error)));
    assert(strstr(error, "Connection refused"));
    const char *invalid[] = {
        "", "not json", "[]", "{", "{}",
        R"({"end":{"sum_sent":{"seconds":10,"bits_per_second":90000000}}})",
        R"({"end":{"sum_received":{"seconds":0,"bits_per_second":90000000}}})",
        R"({"end":{"sum_received":{"seconds":10,"bits_per_second":-1}}})",
        R"({"end":{"sum_received":{"seconds":10,"bits_per_second":"94"}}})"
    };
    for(const char *json : invalid) assert(!parse_rate(json, &mbps, error, sizeof(error)));
    puts("Speed JSON: final receiver rate and 10 invalid/error cases passed");
}
