#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <string>

namespace rtsp_finder {

struct MacAddress {
    unsigned char bytes[6];

    MacAddress();
    std::wstring CanonicalColon() const;
    std::wstring CompactUpper() const;
};

// Accepts exactly six hexadecimal pairs separated consistently by ':' or '-'.
bool ParseMacAddress(const std::wstring& input, MacAddress& mac);

std::string WideToUtf8(const std::wstring& value);
std::wstring Utf8ToWide(const std::string& value);
std::string PercentEncodeUserInfo(const std::wstring& value);
std::string BuildRtspUrl(const std::wstring& username,
                         const std::wstring& password,
                         const std::wstring& ip);
std::wstring BuildShortcutFileName(const MacAddress& mac);

// Writes an Internet Shortcut (.url) atomically into directory.
bool WriteUrlShortcut(const std::wstring& directory,
                      const std::wstring& fileName,
                      const std::string& url,
                      std::wstring& fullPath,
                      std::wstring& error);

struct SearchCallbacks {
    void (*onProgress)(void* user, int done, int total);
    void* user;
};

struct SearchResult {
    bool found;
    std::wstring ip;
    std::wstring source;
    std::wstring detail;
    int scannedHosts;
    int adapterCount;

    SearchResult();
};

// Looks for mac on active local IPv4 subnets. The supplied flag is polled so
// the caller can stop an in-flight scan when its window closes.
SearchResult FindIpByMac(const MacAddress& mac,
                         const SearchCallbacks& callbacks,
                         volatile LONG* cancelFlag);

}  // namespace rtsp_finder
