#include "../locator.h"

#include <cstdio>

using namespace rtsp_finder;

namespace {

void CALLBACK OnProgress(void*, int done, int total) {
    if (total > 0) {
        std::fprintf(stderr, "\rprogress: %d / %d", done, total);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: search_smoke MAC_ADDRESS\n");
        return 2;
    }

    MacAddress mac;
    if (!ParseMacAddress(Utf8ToWide(argv[1]), mac)) {
        std::fprintf(stderr, "invalid MAC address\n");
        return 2;
    }

    volatile LONG cancel = 0;
    SearchCallbacks callbacks;
    callbacks.onProgress = OnProgress;
    callbacks.user = NULL;
    SearchResult result = FindIpByMac(mac, callbacks, &cancel);
    std::fprintf(stderr, "\r");

    std::printf("found=%s\n", result.found ? "true" : "false");
    std::printf("ip=%s\n", WideToUtf8(result.ip).c_str());
    std::printf("source=%s\n", WideToUtf8(result.source).c_str());
    std::printf("detail=%s\n", WideToUtf8(result.detail).c_str());
    std::printf("scanned=%d\n", result.scannedHosts);
    std::printf("adapters=%d\n", result.adapterCount);
    return result.found ? 0 : 1;
}
