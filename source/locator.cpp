#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif

#include "locator.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <wincrypt.h>
#include <iphlpapi.h>
#include <iptypes.h>
#include <mswsock.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace rtsp_finder {
namespace {

struct InterfaceAddress {
    DWORD ifIndex;
    IPAddr localIp;
    int prefixLength;
};

struct AdapterSnapshot {
    std::vector<InterfaceAddress> interfaces;
    bool localMatch;
    std::wstring localIp;

    AdapterSnapshot() : localMatch(false) {}
};

struct Candidate {
    IPAddr destination;
};

std::wstring FormatWindowsError(DWORD code) {
    wchar_t* buffer = NULL;
    DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD length = FormatMessageW(flags, NULL, code, 0,
                                  reinterpret_cast<LPWSTR>(&buffer), 0, NULL);
    if (length == 0 || buffer == NULL) {
        wchar_t fallback[64];
        std::swprintf(fallback, 64, L"Windows 错误 %lu", static_cast<unsigned long>(code));
        return std::wstring(fallback);
    }

    std::wstring message(buffer, length);
    LocalFree(buffer);
    while (!message.empty() &&
           (message[message.size() - 1] == L'\r' ||
            message[message.size() - 1] == L'\n' ||
            message[message.size() - 1] == L' ')) {
        message.erase(message.size() - 1);
    }
    return message;
}

int HexDigit(wchar_t value) {
    if (value >= L'0' && value <= L'9') {
        return static_cast<int>(value - L'0');
    }
    if (value >= L'a' && value <= L'f') {
        return static_cast<int>(value - L'a') + 10;
    }
    if (value >= L'A' && value <= L'F') {
        return static_cast<int>(value - L'A') + 10;
    }
    return -1;
}

std::wstring Trim(const std::wstring& input) {
    size_t start = 0;
    while (start < input.size() &&
           (input[start] == L' ' || input[start] == L'\t' ||
            input[start] == L'\r' || input[start] == L'\n')) {
        ++start;
    }
    size_t end = input.size();
    while (end > start &&
           (input[end - 1] == L' ' || input[end - 1] == L'\t' ||
            input[end - 1] == L'\r' || input[end - 1] == L'\n')) {
        --end;
    }
    return input.substr(start, end - start);
}

std::wstring IpToString(IPAddr address) {
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&address);
    wchar_t buffer[32];
    std::swprintf(buffer, 32, L"%u.%u.%u.%u",
                  static_cast<unsigned int>(bytes[0]),
                  static_cast<unsigned int>(bytes[1]),
                  static_cast<unsigned int>(bytes[2]),
                  static_cast<unsigned int>(bytes[3]));
    return std::wstring(buffer);
}

bool IsCancelled(volatile LONG* cancelFlag) {
    return cancelFlag != NULL &&
           InterlockedCompareExchange(cancelFlag, 0, 0) != 0;
}

bool IsUnicastIpv4(IPAddr address) {
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&address);
    if (bytes[0] == 0 || bytes[0] == 127 || bytes[0] >= 224) {
        return false;
    }
    return true;
}

bool LoadAdapterSnapshot(const MacAddress& target,
                         AdapterSnapshot& snapshot,
                         std::wstring& error) {
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST |
                        GAA_FLAG_SKIP_MULTICAST |
                        GAA_FLAG_SKIP_DNS_SERVER;
    ULONG bufferLength = 32 * 1024;
    std::vector<unsigned char> buffer(bufferLength);
    PIP_ADAPTER_ADDRESSES adapters = NULL;
    DWORD status = ERROR_BUFFER_OVERFLOW;

    for (int attempt = 0; attempt < 4; ++attempt) {
        adapters = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(&buffer[0]);
        status = GetAdaptersAddresses(AF_INET, flags, NULL, adapters, &bufferLength);
        if (status == ERROR_BUFFER_OVERFLOW) {
            buffer.resize(bufferLength);
            continue;
        }
        break;
    }

    if (status == ERROR_NO_DATA) {
        error = L"未发现可用的 IPv4 网络接口。";
        return false;
    }
    if (status != NO_ERROR) {
        error = L"无法读取网络接口：" + FormatWindowsError(status);
        return false;
    }

    for (PIP_ADAPTER_ADDRESSES adapter = adapters;
         adapter != NULL;
         adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp ||
            adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
            adapter->IfType == IF_TYPE_TUNNEL) {
            continue;
        }

        bool physicalMatches =
            adapter->PhysicalAddressLength >= 6 &&
            std::memcmp(adapter->PhysicalAddress, target.bytes, 6) == 0;

        for (PIP_ADAPTER_UNICAST_ADDRESS unicast = adapter->FirstUnicastAddress;
             unicast != NULL;
             unicast = unicast->Next) {
            if (unicast->Address.lpSockaddr == NULL ||
                unicast->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            if (unicast->DadState == IpDadStateInvalid ||
                unicast->DadState == IpDadStateDuplicate) {
                continue;
            }

            const sockaddr_in* address =
                reinterpret_cast<const sockaddr_in*>(unicast->Address.lpSockaddr);
            IPAddr localIp = address->sin_addr.S_un.S_addr;
            if (!IsUnicastIpv4(localIp)) {
                continue;
            }

            InterfaceAddress entry;
            entry.ifIndex = adapter->IfIndex;
            entry.localIp = localIp;
            entry.prefixLength = static_cast<int>(unicast->OnLinkPrefixLength);
            if (entry.prefixLength <= 0 || entry.prefixLength > 32) {
                entry.prefixLength = 24;
            }
            snapshot.interfaces.push_back(entry);

            if (physicalMatches && !snapshot.localMatch) {
                snapshot.localMatch = true;
                snapshot.localIp = IpToString(localIp);
            }
        }
    }

    return !snapshot.interfaces.empty();
}

bool SendArpAndCompare(IPAddr destination,
                       IPAddr source,
                       const MacAddress& target) {
    ULONG mac[2];
    std::memset(mac, 0, sizeof(mac));
    ULONG macLength = 6;
    DWORD status = SendARP(destination, source, mac, &macLength);
    if (status != NO_ERROR || macLength < 6) {
        return false;
    }
    return std::memcmp(mac, target.bytes, 6) == 0;
}

bool FindInArpCache(const MacAddress& target,
                    const std::vector<InterfaceAddress>& interfaces,
                    volatile LONG* cancelFlag,
                    std::wstring& ip) {
    if (IsCancelled(cancelFlag)) {
        return false;
    }

    ULONG size = 0;
    DWORD status = GetIpNetTable(NULL, &size, TRUE);
    if (status != ERROR_INSUFFICIENT_BUFFER || size == 0) {
        return false;
    }

    std::vector<unsigned char> buffer(size);
    PMIB_IPNETTABLE table =
        reinterpret_cast<PMIB_IPNETTABLE>(&buffer[0]);
    status = GetIpNetTable(table, &size, TRUE);
    if (status == ERROR_NO_DATA) {
        return false;
    }
    if (status != NO_ERROR) {
        return false;
    }

    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_IPNETROW& row = table->table[i];
        if (row.dwPhysAddrLen < 6 ||
            !IsUnicastIpv4(row.dwAddr) ||
            std::memcmp(row.bPhysAddr, target.bytes, 6) != 0) {
            continue;
        }
        if (IsCancelled(cancelFlag)) {
            return false;
        }

        IPAddr source = 0;
        for (size_t j = 0; j < interfaces.size(); ++j) {
            if (interfaces[j].ifIndex == row.dwIndex) {
                source = interfaces[j].localIp;
                break;
            }
        }

        // A fresh SendARP both validates stale cache rows and gives the entry
        // a chance to resolve if Windows evicted it after GetIpNetTable.
        if (SendArpAndCompare(row.dwAddr, source, target)) {
            ip = IpToString(row.dwAddr);
            return true;
        }
    }
    return false;
}

void BuildCandidates(const std::vector<InterfaceAddress>& interfaces,
                     std::vector<Candidate>& candidates) {
    // Normal LAN scans cover up to a /22 (1,022 usable hosts). On larger
    // networks, scan the /22 window that contains this computer's address.
    const int maximumWindowPrefix = 22;
    for (size_t i = 0; i < interfaces.size(); ++i) {
        const InterfaceAddress& iface = interfaces[i];
        int windowPrefix = std::max(iface.prefixLength, maximumWindowPrefix);
        if (windowPrefix >= 31) {
            continue;
        }

        const unsigned int hostIp = ntohl(iface.localIp);
        const unsigned int hostMask =
            windowPrefix == 0
                ? 0u
                : (0xFFFFFFFFu << (32 - windowPrefix));
        const unsigned int network = hostIp & hostMask;
        const unsigned int broadcast = network | ~hostMask;

        for (unsigned int host = network + 1; host < broadcast; ++host) {
            if (host == hostIp) {
                continue;
            }
            Candidate candidate;
            candidate.destination = htonl(host);
            candidates.push_back(candidate);
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& left, const Candidate& right) {
                  return left.destination < right.destination;
              });
    candidates.erase(
        std::unique(candidates.begin(), candidates.end(),
                    [](const Candidate& left, const Candidate& right) {
                        return left.destination == right.destination;
                    }),
        candidates.end());
}

bool ProbeLanCandidates(const std::vector<Candidate>& candidates,
                        const SearchCallbacks& callbacks,
                        volatile LONG* cancelFlag,
                        std::wstring& error) {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        error = L"无法初始化局域网探测组件。";
        return false;
    }

    SOCKET socketHandle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socketHandle == INVALID_SOCKET) {
        WSACleanup();
        error = L"无法创建局域网探测套接字。";
        return false;
    }

    // Remote hosts commonly reject UDP on a closed port. Suppress the
    // resulting connection-reset notifications on this unconnected socket.
    BOOL reportReset = FALSE;
    DWORD ioctlBytes = 0;
    WSAIoctl(socketHandle, SIO_UDP_CONNRESET,
             &reportReset, sizeof(reportReset),
             NULL, 0, &ioctlBytes, NULL, NULL);

    sockaddr_in localAddress;
    std::memset(&localAddress, 0, sizeof(localAddress));
    localAddress.sin_family = AF_INET;
    localAddress.sin_addr.s_addr = htonl(INADDR_ANY);
    localAddress.sin_port = 0;
    if (bind(socketHandle,
             reinterpret_cast<sockaddr*>(&localAddress),
             sizeof(localAddress)) == SOCKET_ERROR) {
        closesocket(socketHandle);
        WSACleanup();
        error = L"无法绑定局域网探测端口。";
        return false;
    }

    const unsigned char payload[8] = {
        0x4D, 0x41, 0x43, 0x50, 0x52, 0x4F, 0x42, 0x45
    };
    sockaddr_in destination;
    std::memset(&destination, 0, sizeof(destination));
    destination.sin_family = AF_INET;
    destination.sin_port = htons(5353);

    const int total = static_cast<int>(candidates.size());
    const int batchSize = 48;

    for (int i = 0; i < total; ++i) {
        if (IsCancelled(cancelFlag)) {
            break;
        }
        destination.sin_addr.s_addr = candidates[static_cast<size_t>(i)].destination;
        // A datagram is never expected to be accepted. The outbound packet is
        // enough to put the destination into Windows' ARP/neighbor pipeline.
        sendto(socketHandle,
               reinterpret_cast<const char*>(payload),
               static_cast<int>(sizeof(payload)),
               0,
               reinterpret_cast<const sockaddr*>(&destination),
               sizeof(destination));

        if ((i + 1) % batchSize == 0 || i + 1 == total) {
            if (callbacks.onProgress != NULL) {
                callbacks.onProgress(callbacks.user, i + 1, total);
            }
            if (i + 1 < total && !IsCancelled(cancelFlag)) {
                // Pace each small burst so Windows does not discard neighbor
                // discovery work for a large /22 in one pass.
                Sleep(55);
            }
        }
    }

    closesocket(socketHandle);
    WSACleanup();
    return true;
}

}  // namespace

MacAddress::MacAddress() {
    std::memset(bytes, 0, sizeof(bytes));
}

std::wstring MacAddress::CanonicalColon() const {
    wchar_t buffer[18];
    std::swprintf(buffer, 18, L"%02X:%02X:%02X:%02X:%02X:%02X",
                  bytes[0], bytes[1], bytes[2],
                  bytes[3], bytes[4], bytes[5]);
    return std::wstring(buffer);
}

std::wstring MacAddress::CompactUpper() const {
    wchar_t buffer[13];
    std::swprintf(buffer, 13, L"%02X%02X%02X%02X%02X%02X",
                  bytes[0], bytes[1], bytes[2],
                  bytes[3], bytes[4], bytes[5]);
    return std::wstring(buffer);
}

bool ParseMacAddress(const std::wstring& input, MacAddress& mac) {
    std::wstring value = Trim(input);
    if (value.size() != 17) {
        return false;
    }

    const wchar_t separator = value[2];
    if (separator != L':' && separator != L'-') {
        return false;
    }
    for (size_t i = 2; i < value.size(); i += 3) {
        if (value[i] != separator) {
            return false;
        }
    }

    MacAddress parsed;
    for (int i = 0; i < 6; ++i) {
        int high = HexDigit(value[static_cast<size_t>(i * 3)]);
        int low = HexDigit(value[static_cast<size_t>(i * 3 + 1)]);
        if (high < 0 || low < 0) {
            return false;
        }
        parsed.bytes[i] = static_cast<unsigned char>((high << 4) | low);
    }
    mac = parsed;
    return true;
}

std::string WideToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return std::string();
    }
    int required = WideCharToMultiByte(CP_UTF8, 0,
                                       value.data(), static_cast<int>(value.size()),
                                       NULL, 0, NULL, NULL);
    if (required <= 0) {
        return std::string();
    }
    std::string result(static_cast<size_t>(required), '\0');
    WideCharToMultiByte(CP_UTF8, 0,
                        value.data(), static_cast<int>(value.size()),
                        &result[0], required, NULL, NULL);
    return result;
}

std::wstring Utf8ToWide(const std::string& value) {
    if (value.empty()) {
        return std::wstring();
    }
    int required = MultiByteToWideChar(CP_UTF8, 0,
                                       value.data(), static_cast<int>(value.size()),
                                       NULL, 0);
    if (required <= 0) {
        return std::wstring();
    }
    std::wstring result(static_cast<size_t>(required), L'\0');
    MultiByteToWideChar(CP_UTF8, 0,
                        value.data(), static_cast<int>(value.size()),
                        &result[0], required);
    return result;
}

std::string PercentEncodeUserInfo(const std::wstring& value) {
    static const char hex[] = "0123456789ABCDEF";
    std::string utf8 = WideToUtf8(value);
    std::string encoded;
    encoded.reserve(utf8.size() * 3);

    for (size_t i = 0; i < utf8.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(utf8[i]);
        const bool unreserved =
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '.' || ch == '_' || ch == '~';
        if (unreserved) {
            encoded.push_back(static_cast<char>(ch));
        } else {
            encoded.push_back('%');
            encoded.push_back(hex[(ch >> 4) & 0x0F]);
            encoded.push_back(hex[ch & 0x0F]);
        }
    }
    return encoded;
}

std::string BuildRtspUrl(const std::wstring& username,
                         const std::wstring& password,
                         const std::wstring& ip) {
    return std::string("rtsp://") +
           PercentEncodeUserInfo(username) + ":" +
           PercentEncodeUserInfo(password) + "@" +
           WideToUtf8(ip) + ":554/stream1&channel=1";
}

std::wstring BuildShortcutFileName(const MacAddress& mac) {
    return L"RTSP_" + mac.CompactUpper() + L".url";
}

bool WriteUrlShortcut(const std::wstring& directory,
                      const std::wstring& fileName,
                      const std::string& url,
                      std::wstring& fullPath,
                      std::wstring& error) {
    fullPath = directory;
    if (!fullPath.empty() &&
        fullPath[fullPath.size() - 1] != L'\\' &&
        fullPath[fullPath.size() - 1] != L'/') {
        fullPath.push_back(L'\\');
    }
    fullPath += fileName;

    wchar_t suffix[48];
    std::swprintf(suffix, 48, L".%lu.tmp",
                  static_cast<unsigned long>(GetCurrentProcessId()));
    const std::wstring temporaryPath = fullPath + suffix;
    const std::string content =
        std::string("[InternetShortcut]\r\nURL=") + url + "\r\n";

    HANDLE file = CreateFileW(temporaryPath.c_str(),
                              GENERIC_WRITE,
                              0,
                              NULL,
                              CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL,
                              NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法创建快捷方式：" +
                FormatWindowsError(GetLastError());
        return false;
    }

    DWORD written = 0;
    BOOL writeOk = WriteFile(file,
                             content.data(),
                             static_cast<DWORD>(content.size()),
                             &written,
                             NULL);
    DWORD writeError = writeOk ? NO_ERROR : GetLastError();
    BOOL closeOk = CloseHandle(file);
    if (!writeOk || written != content.size()) {
        if (writeError == NO_ERROR) {
            writeError = ERROR_DISK_FULL;
        }
        DeleteFileW(temporaryPath.c_str());
        error = L"无法写入快捷方式：" + FormatWindowsError(writeError);
        return false;
    }
    if (!closeOk) {
        DWORD closeError = GetLastError();
        DeleteFileW(temporaryPath.c_str());
        error = L"无法保存快捷方式：" + FormatWindowsError(closeError);
        return false;
    }

    if (!MoveFileExW(temporaryPath.c_str(),
                     fullPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD moveError = GetLastError();
        DeleteFileW(temporaryPath.c_str());
        error = L"无法保存快捷方式：" + FormatWindowsError(moveError);
        return false;
    }
    return true;
}

SearchResult::SearchResult()
    : found(false), scannedHosts(0), adapterCount(0) {}

SearchResult FindIpByMac(const MacAddress& target,
                         const SearchCallbacks& callbacks,
                         volatile LONG* cancelFlag) {
    SearchResult result;
    AdapterSnapshot snapshot;
    std::wstring error;
    if (!LoadAdapterSnapshot(target, snapshot, error)) {
        result.detail = error.empty()
                            ? L"未发现可用的 IPv4 网络接口。"
                            : error;
        return result;
    }

    std::vector<DWORD> adapterIds;
    for (size_t i = 0; i < snapshot.interfaces.size(); ++i) {
        DWORD id = snapshot.interfaces[i].ifIndex;
        if (std::find(adapterIds.begin(), adapterIds.end(), id) ==
            adapterIds.end()) {
            adapterIds.push_back(id);
        }
    }
    result.adapterCount = static_cast<int>(adapterIds.size());

    if (snapshot.localMatch) {
        result.found = true;
        result.ip = snapshot.localIp;
        result.source = L"本机网卡";
        result.detail = L"该 MAC 地址属于本机网卡。";
        return result;
    }

    if (callbacks.onProgress != NULL) {
        callbacks.onProgress(callbacks.user, 0, 0);
    }

    std::wstring cachedIp;
    if (FindInArpCache(target, snapshot.interfaces, cancelFlag, cachedIp)) {
        result.found = true;
        result.ip = cachedIp;
        result.source = L"ARP 缓存";
        result.detail = L"已在 ARP 缓存中定位目标设备。";
        return result;
    }
    if (IsCancelled(cancelFlag)) {
        result.detail = L"查找已取消。";
        return result;
    }

    std::vector<Candidate> candidates;
    BuildCandidates(snapshot.interfaces, candidates);
    result.scannedHosts = static_cast<int>(candidates.size());
    if (candidates.empty()) {
        result.detail = L"当前网络接口没有可扫描的 IPv4 网段。";
        return result;
    }

    std::wstring probeError;
    if (!ProbeLanCandidates(candidates, callbacks, cancelFlag, probeError)) {
        result.detail = probeError;
        return result;
    }
    if (IsCancelled(cancelFlag)) {
        result.detail = L"查找已取消。";
        return result;
    }

    // ARP resolution can finish a few milliseconds after the ICMP wait ends,
    // especially for Wi-Fi clients. Poll briefly before declaring a miss.
    std::wstring discoveredIp;
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (IsCancelled(cancelFlag)) {
            result.detail = L"查找已取消。";
            return result;
        }
        if (FindInArpCache(target, snapshot.interfaces, cancelFlag, discoveredIp)) {
            result.found = true;
            result.ip = discoveredIp;
            result.source = L"局域网扫描";
            result.detail = L"已通过局域网扫描定位目标设备。";
            return result;
        }
        if (attempt < 7) {
            Sleep(120);
        }
    }

    result.detail =
        L"未找到该 MAC 地址。请确认目标设备在线，并与本机处于同一局域网。";
    return result;
}

}  // namespace rtsp_finder
