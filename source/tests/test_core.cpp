#include "../locator.h"
#include "../config_history.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace rtsp_finder;

namespace {

int g_failures = 0;

void Check(bool condition, const char* name) {
    if (condition) {
        std::printf("PASS  %s\n", name);
    } else {
        std::printf("FAIL  %s\n", name);
        ++g_failures;
    }
}

std::string ReadAll(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return std::string();
    }
    char buffer[1024];
    DWORD read = 0;
    std::string result;
    while (ReadFile(file, buffer, sizeof(buffer), &read, NULL) && read > 0) {
        result.append(buffer, read);
    }
    CloseHandle(file);
    return result;
}

bool WriteText(const std::wstring& path, const std::string& text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()),
                        &written, NULL);
    CloseHandle(file);
    return ok && written == text.size();
}

}  // namespace

int main() {
    MacAddress mac;
    Check(ParseMacAddress(L"5C:DE:34:2D:F4:D4", mac),
          "parse colon-separated MAC");
    Check(mac.CanonicalColon() == L"5C:DE:34:2D:F4:D4",
          "canonical colon form");

    Check(ParseMacAddress(L"  5c-de-34-2d-f4-d4  ", mac),
          "parse lowercase hyphen-separated MAC");
    Check(mac.CompactUpper() == L"5CDE342DF4D4",
          "compact uppercase form");

    Check(!ParseMacAddress(L"5C:DE-34:2D:F4:D4", mac),
          "reject mixed separators");
    Check(!ParseMacAddress(L"5C:DE:34:2D:F4", mac),
          "reject short MAC");
    Check(!ParseMacAddress(L"5C:DE:34:2D:F4:GG", mac),
          "reject non-hex MAC");
    Check(!ParseMacAddress(L"5CDE342DF4D4", mac),
          "reject MAC without separators");

    Check(BuildRtspUrl(L"admin", L"secret", L"192.168.10.105") ==
              "rtsp://admin:secret@192.168.10.105:554/stream1&channel=1",
          "build requested RTSP URL");
    Check(BuildRtspUrl(L"camera user", L"p@ss:word /?#", L"10.0.0.8") ==
              "rtsp://camera%20user:p%40ss%3Aword%20%2F%3F%23@10.0.0.8:554/stream1&channel=1",
          "percent-encode reserved user-info characters");
    Check(PercentEncodeUserInfo(L"摄像头") ==
              "%E6%91%84%E5%83%8F%E5%A4%B4",
          "UTF-8 percent encoding");
    Check(BuildRtspUrlFromTemplate(
              L"rtsp://[用户名]:[密码]@[ip]:554/stream1&channel=1",
              L"admin", L"secret", L"192.168.10.105") ==
              "rtsp://admin:secret@192.168.10.105:554/stream1&channel=1",
          "expand default RTSP template");
    Check(BuildRtspUrlFromTemplate(
              L"rtsp://[用户名]:[密码]@[ip]:554/Streaming/Channels/101",
              L"cam user", L"p@ss", L"10.0.0.8") ==
              "rtsp://cam%20user:p%40ss@10.0.0.8:554/Streaming/Channels/101",
          "expand custom RTSP template");
    Check(!ValidateUrlTemplate(L"rtsp://[用户名]@[ip]:554"),
          "reject template with missing placeholder");

    MacAddress parsed;
    ParseMacAddress(L"5C-DE-34-2D-F4-D4", parsed);
    Check(BuildShortcutFileName(parsed) == L"RTSP_5CDE342DF4D4.url",
          "shortcut file name");

    const std::string testUrl =
        BuildRtspUrl(L"admin", L"test123", L"192.168.10.105");
    wchar_t tempDirectory[MAX_PATH + 1];
    DWORD tempLength = GetTempPathW(MAX_PATH, tempDirectory);
    Check(tempLength > 0 && tempLength < MAX_PATH, "locate temp directory");
    std::wstring tempPath(tempDirectory, tempLength);
    std::wstring fullPath;
    std::wstring error;
    const bool written = WriteUrlShortcut(
        tempPath, L"mac_rtsp_finder_unit_test.url", testUrl, fullPath, error);
    Check(written, "write .url shortcut");
    const std::string expected =
        "[InternetShortcut]\r\n"
        "URL=rtsp://admin:test123@192.168.10.105:554/stream1&channel=1\r\n";
    Check(ReadAll(fullPath) == expected, "shortcut content is exact");
    DeleteFileW(fullPath.c_str());

    const std::wstring configPath =
        tempPath + L"mac_rtsp_finder_unit_test.ini";
    DeleteFileW(configPath.c_str());
    AppConfig generatedConfig;
    std::wstring configError;
    Check(EnsureAndLoadConfig(configPath, generatedConfig, configError),
          "create and load default config.ini");
    Check(generatedConfig.presets.size() == 1 &&
              generatedConfig.presets[0].name == L"水星" &&
              generatedConfig.selectedIndex == 0,
          "default config selects Mercury preset");

    const std::string customConfig =
        "default=海康\r\n\r\n"
        "[水星]\r\n"
        "url=rtsp://[用户名]:[密码]@[ip]:554/stream1&channel=1\r\n\r\n"
        "[海康]\r\n"
        "rtsp=rtsp://[用户名]:[密码]@[ip]:554/Streaming/Channels/101\r\n";
    Check(WriteText(configPath, customConfig), "write custom config.ini");
    Check(EnsureAndLoadConfig(configPath, generatedConfig, configError),
          "load custom config.ini");
    Check(generatedConfig.presets.size() == 2 &&
              generatedConfig.selectedIndex == 1 &&
              generatedConfig.presets[1].name == L"海康",
          "select configured default preset");
    Check(BuildRtspUrlFromTemplate(
              generatedConfig.presets[1].urlTemplate,
              L"admin", L"abc123", L"192.168.1.9") ==
              "rtsp://admin:abc123@192.168.1.9:554/Streaming/Channels/101",
          "use selected preset template");
    DeleteFileW(configPath.c_str());

    const std::wstring historyPath =
        tempPath + L"mac_rtsp_finder_unit_test.csv";
    DeleteFileW(historyPath.c_str());
    std::vector<HistoryRecord> records;
    std::wstring historyError;
    Check(EnsureAndLoadHistory(historyPath, records, historyError) &&
              records.empty(),
          "create empty history.csv");
    HistoryRecord first;
    first.mac = L"5C:DE:34:2D:F4:D4";
    first.username = L"cam,user\"x";
    first.password = L"p@ss:1";
    Check(AppendHistory(historyPath, first, records, historyError),
          "append first CSV history row");
    HistoryRecord second;
    second.mac = L"00:11:22:33:44:55";
    second.username = L"admin";
    second.password = L"secret";
    Check(AppendHistory(historyPath, second, records, historyError),
          "append second CSV history row");
    Check(AppendHistory(historyPath, first, records, historyError),
          "deduplicate repeated CSV history row");
    std::vector<HistoryRecord> reloaded;
    Check(EnsureAndLoadHistory(historyPath, reloaded, historyError),
          "reload CSV history");
    Check(reloaded.size() == 2 &&
              reloaded[0].mac == L"00:11:22:33:44:55" &&
              reloaded[1].username == first.username &&
              reloaded[1].password == first.password,
          "CSV history round-trips commas and quotes");
    Check(ReadAll(historyPath).find("\"cam,user\"\"x\"") !=
              std::string::npos,
          "CSV history escapes RFC 4180 fields");
    DeleteFileW(historyPath.c_str());

    std::printf("\n%s (%d failure%s)\n",
                g_failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
